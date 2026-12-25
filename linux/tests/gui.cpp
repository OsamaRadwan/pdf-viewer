#include "window.h"
#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QDropEvent>
#include <QFileDialog>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPrintDialog>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

namespace viewer {
namespace {
QString sample(QString name) {
    return QFileInfo(".build/fixtures/" + name).absoluteFilePath();
}
QByteArray bytes(QString path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}
} // namespace

// Drive the real window with Qt input events. A dialog watcher also turns any
// unexpected modal prompt into a test failure instead of a stalled test run.
class GuiTests final : public QObject {
    Q_OBJECT
    std::unique_ptr<Window> w;
    Canvas* c{};
    QTimer watcher;
    std::deque<std::function<void(QDialog*)>> prompts;
    QString unexpected;
    int dialogs{};
    bool settled() const { return !w->locked && !w->scheduled && !w->worker.busy() && !w->search.active; }
    void key(Qt::Key k, Qt::KeyboardModifiers modifier = Qt::NoModifier) {
        // A compositor may briefly have no keyboard target after a modal
        // dialog closes, even when QWidget reports an active window.
        auto hasKeyboard = [this] {
            return QApplication::activeWindow() == w.get() && qApp->focusWindow() == w->windowHandle() &&
                   QApplication::focusWidget() && QApplication::focusWidget()->window() == w.get();
        };
        if (!hasKeyboard() && QApplication::platformName() == "xcb")
            w->activateWindow();
        QTRY_VERIFY_WITH_TIMEOUT(hasKeyboard(), 5000);
        QTest::keyClick(QApplication::focusWidget(), k, modifier);
    }
    void invoke(const char* name) {
        auto a = w->cmd(name);
        QVERIFY2(a && a->isEnabled(), name);
        a->trigger();
    }
    QPoint at(double u, double v, int index = 0) {
        auto p = c->pages.frame(index).device({u, v}, c->pages.opts.rotation);
        return {qRound(p.x / c->scaleFactor()), qRound(p.y / c->scaleFactor())};
    }
    void drag(QPoint start, QPoint finish) {
        auto* area = c->viewport();
        QTest::mousePress(area, Qt::LeftButton, {}, start);
        QTest::mouseMove(area, (start + finish) / 2, 5);
        QTest::mouseMove(area, finish, 5);
        QTest::mouseRelease(area, Qt::LeftButton, {}, finish);
    }
    void message(QMessageBox::StandardButton button) {
        prompts.push_back([button](QDialog* dialog) {
            auto box = qobject_cast<QMessageBox*>(dialog);
            if (!box || !box->button(button)) {
                dialog->reject();
                QFAIL("Wrong message box");
            }
            QTest::mouseClick(box->button(button), Qt::LeftButton);
        });
    }
    void enter(QString value, bool password = false) {
        prompts.push_back([value, password](QDialog* dialog) {
            auto field = dialog->findChild<QLineEdit*>(password ? QString{} : "newText");
            if (!field || (password && field->echoMode() != QLineEdit::Password)) {
                dialog->reject();
                QFAIL("Missing input field");
            }
            field->setText(value);
            QTest::keyClick(field, Qt::Key_Return);
            if (dialog->isVisible()) {
                dialog->reject();
                QFAIL("Enter did not submit the form");
            }
        });
    }
    void screenshot(QString file) {
        auto pix = w->grab();
        QVERIFY(pix.save(".build/" + file + ".png"));
    }

#define READY()                                                                                              \
    do {                                                                                                     \
        QTRY_VERIFY_WITH_TIMEOUT(settled() && prompts.empty(), 12000);                                       \
        QVERIFY2(unexpected.isEmpty(), qPrintable(unexpected));                                              \
    } while (false)
#define OPEN(name)                                                                                           \
    do {                                                                                                     \
        w->open(sample(name));                                                                               \
        READY();                                                                                             \
        QCOMPARE(w->path(), sample(name));                                                                   \
        QVERIFY(c->cached() > 0);                                                                            \
    } while (false)

  private Q_SLOTS:
    void initTestCase() {
        connect(&watcher, &QTimer::timeout, this, [this] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog || !dialog->isVisible() || !dialog->isActiveWindow())
                return;
            ++dialogs;
            if (prompts.empty()) {
                unexpected = dialog->windowTitle();
                if (auto* box = qobject_cast<QMessageBox*>(dialog))
                    unexpected += " " + box->text();
                qWarning() << "Unexpected dialog" << unexpected;
                dialog->reject();
                return;
            }
            auto next = std::move(prompts.front());
            prompts.pop_front();
            next(dialog);
        });
        watcher.start(25);
    }
    void init() {
        QSettings().clear();
        unexpected.clear();
        dialogs = 0;
        prompts.clear();
        w = std::make_unique<Window>();
        c = w->canvas;
        w->resize(1120, 820);
        w->show();
        if (QApplication::platformName() == "xcb")
            w->activateWindow();
        QVERIFY(QTest::qWaitForWindowExposed(w.get()));
        QTRY_VERIFY(w->isActiveWindow());
    }
    void cleanup() {
        w.reset();
        QCoreApplication::processEvents();
        QCOMPARE(textBytes.current(), size_t(0));
        QCOMPARE(rasterFlight.current(), size_t(0));
        QVERIFY2(unexpected.isEmpty(), qPrintable(unexpected));
    }
    void navigate() {
        QVERIFY(!w->cmd("save")->isEnabled());
        screenshot("welcome");
        OPEN("m04-links.pdf");
        QCOMPARE(w->info.pages, 4);
        QCOMPARE(c->pages.page, 0);
        QVERIFY(c->readyAt(0));
        key(Qt::Key_F4);
        QTRY_VERIFY(w->sidebar->isVisible());
        READY();
        screenshot("reading");
        auto* list = w->sidebar->findChild<QListView*>("pages");
        QCOMPARE(list->model()->rowCount(), 4);
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {},
                          list->visualRect(list->model()->index(1, 0)).center());
        QTRY_COMPARE(c->pages.page, 1);
        key(Qt::Key_Left, Qt::AltModifier);
        READY();
        QCOMPARE(c->pages.page, 0);
        key(Qt::Key_Right, Qt::AltModifier);
        READY();
        QCOMPARE(c->pages.page, 1);
        c->setFocus();
        key(Qt::Key_G, Qt::ControlModifier);
        QVERIFY(w->pageBox->hasFocus());
        QTest::keyClicks(w->pageBox, "3");
        key(Qt::Key_Return);
        READY();
        QCOMPARE(c->pages.page, 2);
        key(Qt::Key_Home, Qt::ControlModifier);
        READY();
        QCOMPARE(c->pages.page, 0);
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, at(.16, .81));
        READY();
        QCOMPARE(c->pages.page, 3);
        key(Qt::Key_Left, Qt::AltModifier);
        READY();
        QCOMPARE(c->pages.page, 0);
        w->sidebar->setCurrentIndex(1);
        READY();
        auto tree = w->sidebar->findChild<QTreeWidget*>("outline");
        QCOMPARE(tree->topLevelItemCount(), 2);
        auto first = tree->topLevelItem(0);
        QCOMPARE(first->text(0), "Section 1");
        first->setExpanded(true);
        READY();
        QCOMPARE(first->childCount(), 2);
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {},
                          tree->visualItemRect(first->child(1)).center());
        READY();
        QCOMPARE(c->pages.page, 2);
        key(Qt::Key_W, Qt::ControlModifier);
        QTRY_COMPARE(w->info.pages, 0);
        QCOMPARE(w->stack->currentIndex(), 0);
        QVERIFY(!QSettings().contains("files"));
    }
    void zoomAndTheme() {
        OPEN("o01.pdf");
        key(Qt::Key_1, Qt::ControlModifier);
        READY();
        QCOMPARE(c->pages.opts.fit, Fit::Manual);
        QCOMPARE(c->zoom(), 1.);
        key(Qt::Key_2, Qt::ControlModifier);
        READY();
        QCOMPARE(c->pages.opts.fit, Fit::Width);
        key(Qt::Key_R, Qt::ControlModifier);
        READY();
        QCOMPARE(c->pages.opts.rotation, 1);
        QVERIFY(!w->dirty());
        key(Qt::Key_R, Qt::ControlModifier | Qt::ShiftModifier);
        key(Qt::Key_0, Qt::ControlModifier);
        READY();
        QCOMPARE(c->pages.opts.rotation, 0);
        QCOMPARE(c->pages.opts.fit, Fit::Page);
        invoke("light");
        READY();
        auto before = c->viewport()->grab().toImage();
        auto center = at(.5, .4) * before.devicePixelRatio();
        invoke("dark");
        READY();
        QVERIFY(w->palette().window().color().lightness() < 128);
        auto after = c->viewport()->grab().toImage();
        QCOMPARE(before.pixelColor(center), after.pixelColor(center));
        QVERIFY(before.pixelColor(0, 0) != after.pixelColor(0, 0));
        QCOMPARE(w->settings.value("theme").toInt(), int(Theme::Dark));
        invoke("system");
        QVERIFY(QMetaObject::invokeMethod(&w->theme, "changed", Q_ARG(QString, "org.freedesktop.appearance"),
                                          Q_ARG(QString, "color-scheme"),
                                          Q_ARG(QDBusVariant, QDBusVariant(1u))));
        QVERIFY(w->palette().window().color().lightness() < 128);
        QVERIFY(QMetaObject::invokeMethod(&w->theme, "changed", Q_ARG(QString, "org.freedesktop.appearance"),
                                          Q_ARG(QString, "color-scheme"),
                                          Q_ARG(QDBusVariant, QDBusVariant(2u))));
        QVERIFY(w->palette().window().color().lightness() > 128);
        invoke("continuous");
        QVERIFY(!c->pages.opts.continuous);
        key(Qt::Key_F11);
        QTRY_VERIFY(w->isFullScreen());
        key(Qt::Key_Escape);
        QTRY_VERIFY(!w->isFullScreen());
    }
    void selectionAndSearch() {
        OPEN("o02 دليل المدينة.pdf");
        key(Qt::Key_A, Qt::ControlModifier);
        READY();
        QVERIFY(c->selection().contains("The city in spring"));
        key(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QApplication::clipboard()->text(), c->selection());
        key(Qt::Key_F, Qt::ControlModifier);
        QVERIFY(w->query->hasFocus());
        QTest::keyClicks(w->query, "observation");
        key(Qt::Key_Return);
        READY();
        QVERIFY(c->match);
        QCOMPARE(c->match->page, 0);
        key(Qt::Key_F3);
        READY();
        QCOMPARE(c->match->page, 1);
        key(Qt::Key_F3);
        READY();
        QCOMPARE(c->match->page, 0);
        key(Qt::Key_F3, Qt::ShiftModifier);
        READY();
        QCOMPARE(c->match->page, 1);
        w->matchCase->setChecked(true);
        key(Qt::Key_Return);
        READY();
        QVERIFY(!c->match);
        QCOMPARE(w->findLabel->text(), "No matches");
        key(Qt::Key_Escape);
        QVERIFY(!w->findbar->isVisible());
        OPEN("m01-arabic.pdf");
        invoke("find");
        w->query->setText("مرحبا");
        key(Qt::Key_Return);
        READY();
        QVERIFY(c->match && !c->match->boxes.empty());
        QCOMPARE(c->selection(), "مرحبا");
        invoke("endFind");
        drag(at(.095, .155), at(.38, .155));
        QVERIFY(c->selection().contains("walk"));
        OPEN("m02-mixed-scan.pdf");
        invoke("find");
        w->query->setText("Observation 0002");
        key(Qt::Key_Return);
        READY();
        QVERIFY(c->match && c->match->page == 1);
        QCOMPARE(c->pages.page, 1);
    }
    void compactToolbar() {
        OPEN("o01.pdf");
        invoke("edit");
        for (int width : {1120, 1024, 860, 760}) {
            w->resize(width, 690);
            for (const char* mode : {"pick", "pen", "highlight", "add"}) {
                invoke(mode);
                READY();
                QTRY_VERIFY(w->tools->widgetForAction(w->cmd("done"))->isVisible());
                QVERIFY(w->tools->widgetForAction(w->cmd("undo"))->isVisible());
                QVERIFY(w->tools->widgetForAction(w->cmd("redo"))->isVisible());
            }
        }
        w->resize(650, 510);
        READY();
        screenshot("compact");
    }
    void editAndSave() {
        OPEN("o01.pdf");
        auto source = bytes(w->path());
        key(Qt::Key_E, Qt::ControlModifier);
        READY();
        QVERIFY(w->editing && c->tool == Tool::Pick);
        QVERIFY(!w->cmd("deletePage")->isEnabled());
        enter("An edited field guide");
        QTest::mouseDClick(c->viewport(), Qt::LeftButton, {}, at(.27, .155));
        READY();
        QCOMPARE(w->draft.size(), size_t(1));
        QVERIFY(w->dirty());
        QCOMPARE(w->draft.front()->label.text, L"An edited field guide");
        invoke("add");
        enter("Café déjà vu");
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, at(.12, .82));
        READY();
        QCOMPARE(w->draft.size(), size_t(2));
        invoke("highlight");
        drag(at(.084, .513), at(.45, .542));
        READY();
        QCOMPARE(w->draft.size(), size_t(3));
        invoke("pen");
        w->stroke->setValue(3);
        drag(at(.6, .82), at(.75, .78));
        READY();
        QCOMPARE(w->draft.size(), size_t(4));
        invoke("pick");
        READY();
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, at(.26, .15));
        QVERIFY(c->selected.valid());
        invoke("dark");
        READY();
        screenshot("editing-dark");
        invoke("light");
        READY();
        screenshot("editing-light");
        QSignalSpy undoSignal(w->cmd("undo"), &QAction::triggered);
        QVERIFY(w->cmd("undo")->isEnabled());
        key(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(undoSignal.count(), 1);
        READY();
        QCOMPARE(w->draft.size(), size_t(3));
        key(Qt::Key_Y, Qt::ControlModifier);
        READY();
        QCOMPARE(w->draft.size(), size_t(4));
        invoke("done");
        QVERIFY(!w->editing);
        message(QMessageBox::Cancel);
        key(Qt::Key_W, Qt::ControlModifier);
        READY();
        QVERIFY(w->dirty() && w->info.pages == 1);
        message(QMessageBox::Ok);
        w->save(w->path(), true);
        READY();
        QVERIFY(w->dirty());
        auto output = QFileInfo(".build/gui-edited.pdf").absoluteFilePath();
        w->save(output, true);
        READY();
        QVERIFY(!w->dirty() && bytes(output).size() > 3000);
        QCOMPARE(bytes(w->path()), source);
        w->open(output);
        READY();
        invoke("select");
        READY();
        auto body = c->selection();
        QVERIFY(body.contains("An edited field guide"));
        QVERIFY(body.contains("Café déjà vu"));
        QVERIFY(!body.contains("A walk among trees"));
        QCOMPARE(bytes(sample("o01.pdf")), source);
    }
    void objectsAndPages() {
        OPEN("m02-mixed-scan.pdf");
        invoke("edit");
        READY();
        key(Qt::Key_F6);
        READY();
        QVERIFY(c->selected.valid() && c->selected.image);
        drag(at(.2, .3), at(.24, .35));
        READY();
        QCOMPARE(w->draft.size(), size_t(1));
        QCOMPARE(w->draft.back()->kind, EditKind::Move);
        QVERIFY(c->selected.valid() && c->selected.image);
        auto left = c->selected.bounds.left;
        key(Qt::Key_Right);
        READY();
        key(Qt::Key_Right, Qt::ShiftModifier);
        READY();
        QVERIFY(c->selected.valid() && std::abs(c->selected.bounds.left - left - 11. / 612) < .0001);
        invoke("next");
        READY();
        QVERIFY(!c->selected.valid() && !w->cmd("remove")->isEnabled());
        invoke("prev");
        READY();
        key(Qt::Key_F6);
        READY();
        key(Qt::Key_Delete);
        READY();
        QCOMPARE(w->draft.size(), size_t(4));
        QCOMPARE(w->draft.back()->kind, EditKind::Remove);
        invoke("undo");
        READY();
        auto size = c->pages.geometry(0).points;
        invoke("rotatePage");
        READY();
        QCOMPARE(c->pages.geometry(0).points.w, size.h);
        message(QMessageBox::Yes);
        invoke("deletePage");
        READY();
        QCOMPARE(w->info.pages, 1);
        QVERIFY(!w->cmd("deletePage")->isEnabled());
        invoke("undo");
        READY();
        QCOMPARE(w->info.pages, 2);
        message(QMessageBox::Discard);
        invoke("close");
        READY();
        QCOMPARE(w->info.pages, 0);
    }
    void passwordAndErrors() {
        OPEN("o01.pdf");
        message(QMessageBox::Ok);
        w->open(sample("invalid.pdf"));
        READY();
        QCOMPARE(w->path(), sample("o01.pdf"));
        enter("wrong", true);
        enter("leaf", true);
        OPEN("m07-protected.pdf");
        QVERIFY(!w->cmd("print")->isEnabled());
        QVERIFY(!w->cmd("edit")->isEnabled());
        QVERIFY(!w->cmd("select")->isEnabled());
        invoke("find");
        w->query->setText("trees");
        key(Qt::Key_Return);
        READY();
        QVERIFY(c->match && c->selection().isEmpty());
        auto copy = QStringLiteral(".build/locked-copy.pdf");
        w->save(copy, true);
        READY();
        QCOMPARE(bytes(w->path()), bytes(copy));
        QCOMPARE(dialogs, 3);
    }
    void savePromptAndPrint() {
        OPEN("o01.pdf");
        auto source = bytes(w->path());
        auto printCopy = [this](QString path) {
            auto printer = std::make_shared<QPrinter>(QPrinter::HighResolution);
            printer->setOutputFormat(QPrinter::PdfFormat);
            printer->setOutputFileName(QFileInfo(path).absoluteFilePath());
            printer->setResolution(300);
            printer->setPageSize(QPageSize(QPageSize::Letter));
            w->startPrint(printer, false);
        };
        printCopy(".build/print-before.pdf");
        READY();
        invoke("edit");
        invoke("highlight");
        drag(at(.08, .5), at(.55, .56));
        READY();
        QVERIFY(w->dirty());
        printCopy(".build/print-draft.pdf");
        READY();
        QVERIFY(w->dirty());
        QCOMPARE(bytes(w->path()), source);
        QVERIFY(bytes(".build/print-draft.pdf").startsWith("%PDF-"));
        message(QMessageBox::Save);
        prompts.push_back([](QDialog* dialog) {
            dialog->reject();
            QVERIFY(qobject_cast<QFileDialog*>(dialog));
        });
        invoke("close");
        READY();
        QVERIFY(w->ready() && w->dirty());
        message(QMessageBox::Discard);
        message(QMessageBox::Ok);
        w->open(sample("truncated.pdf"));
        READY();
        QVERIFY(w->ready() && w->dirty());
        QCOMPARE(w->draft.size(), size_t(1));
        QCOMPARE(bytes(w->path()), source);
        message(QMessageBox::Discard);
        invoke("reload");
        READY();
        QVERIFY(!w->dirty() && w->draft.empty());
    }
    void dropAndResume() {
        auto file = sample("m04-links.pdf");
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(file)});
        QDragEnterEvent enter({10, 20}, Qt::CopyAction, &mime, Qt::LeftButton, {});
        QApplication::sendEvent(w.get(), &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop({10, 20}, Qt::CopyAction, &mime, Qt::LeftButton, {});
        QApplication::sendEvent(w.get(), &drop);
        QVERIFY(drop.isAccepted());
        READY();
        QCOMPARE(w->path(), file);
        w->recents();
        auto choices = w->recent->actions();
        choices[0]->trigger();
        w->recents();
        w->recent->actions()[1]->trigger();
        invoke("last");
        READY();
        invoke("close");
        READY();
        QCOMPARE(w->remembered(file), 3);
        OPEN("m04-links.pdf");
        QCOMPARE(c->pages.page, 3);
        w->recents();
        w->recent->actions().front()->trigger();
        QVERIFY(!w->settings.contains("files") && !w->settings.contains("positions"));
    }
    void stress() {
        OPEN("s03-poster.pdf");
        c->setZoom(Fit::Manual, 8.);
        c->goTo({0, {.5, .5}}, c->center());
        READY();
        QCOMPARE(c->zoom(), 8.);
        QVERIFY(c->cached() <= pageBudget);
        OPEN("s01-long.pdf");
        invoke("panel");
        for (int i = 0; i < 75; ++i)
            c->jump((i * 853) % 2000);
        c->jump(1999);
        READY();
        QCOMPARE(c->pages.page, 1999);
        QVERIFY(c->cached() <= pageBudget);
        invoke("find");
        w->query->setText("missing phrase");
        key(Qt::Key_Return);
        QTest::qWait(20);
        invoke("endFind");
        READY();
        QVERIFY(!w->search.active);
        w->open(sample("o01.pdf"));
        key(Qt::Key_Escape);
        READY();
        QVERIFY(w->info.pages == 2000 || w->info.pages == 1);
        QVERIFY(w->ready());
    }
};
} // namespace viewer

int main(int argc, char** argv) {
    QTemporaryDir settings;
    if (!settings.isValid())
        return 2;
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(settings.path()));
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    app.setOrganizationName("PDFViewerTests");
    app.setApplicationName("GUI");
    app.setWindowIcon(QIcon(":/pdf-viewer.png"));
    viewer::GuiTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "gui.moc"
