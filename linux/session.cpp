#include "window.h"
#include "print.h"
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPrintDialog>
#include <QTimer>
#include <QVBoxLayout>

namespace viewer {
namespace {
struct Snapshot {
    DocumentInfo info;
    Size size;
    int page;
    std::unique_ptr<Raster> preview;
};
// Commit on the worker only after the candidate can be displayed.
Snapshot commit(Worker::File& current, Worker::File next, Id version, int page, int rotation,
                const Cancel& stop) {
    page = std::clamp(page, 0, next->info().pages - 1);
    auto size = next->size(page);
    auto tile = previewTile(version, page, size, rotation, 800, 900, Purpose::Screen);
    auto preview = next->render(tile, stop);
    check(stop);
    current = std::move(next);
    return {current->info(), size, page, std::move(preview)};
}
bool confirmReplacement(QWidget* parent, const QString& file) {
    QMessageBox box(QMessageBox::Question, QObject::tr("Replace existing file?"), {},
                    QMessageBox::Yes | QMessageBox::Cancel, parent);
    box.setTextFormat(Qt::PlainText);
    box.setText(QObject::tr("Replace the existing file?\n\n%1").arg(file));
    box.setDefaultButton(QMessageBox::Cancel);
    return box.exec() == QMessageBox::Yes;
}
} // namespace
void Window::remember() {
    if (!info.pages || !settings.value("history", false).toBool())
        return;
    settings.sync();
    if (!settings.value("history").toBool())
        return;
    auto list = settings.value("files").toStringList();
    auto positions = settings.value("positions").toMap();
    auto name = path();
    list.removeAll(name);
    list.prepend(name);
    while (list.size() > 10)
        positions.remove(list.takeLast());
    settings.setValue("files", list);
    if (settings.value("restore").toBool()) {
        positions[name] = canvas->pages.page;
        settings.setValue("positions", positions);
    }
    settings.sync();
}
int Window::remembered(const QString& file) const {
    if (!settings.value("history").toBool() || !settings.value("restore").toBool())
        return 0;
    return settings.value("positions").toMap().value(QFileInfo(file).absoluteFilePath(), 0).toInt();
}
void Window::recents() {
    settings.sync();
    recent->clear();
    bool enabled = settings.value("history", false).toBool();
    auto* history = recent->addAction(tr("Remember recent files"));
    history->setCheckable(true);
    history->setChecked(enabled);
    connect(history, &QAction::triggered, this, [this](bool on) {
        settings.setValue("history", on);
        if (on)
            remember();
        else {
            settings.remove("files");
            settings.remove("positions");
            settings.remove("restore");
        }
        settings.sync();
    });
    auto* restore = recent->addAction(tr("Resume on last page"));
    restore->setCheckable(true);
    restore->setEnabled(enabled);
    restore->setChecked(enabled && settings.value("restore", false).toBool());
    connect(restore, &QAction::triggered, this, [this](bool on) {
        settings.setValue("restore", on);
        if (!on)
            settings.remove("positions");
        settings.sync();
    });
    if (!enabled)
        return;
    recent->addSeparator();
    for (auto file : settings.value("files").toStringList()) {
        auto* entry = recent->addAction(QFileInfo(file).fileName().replace("&", "&&"));
        entry->setToolTip(file);
        connect(entry, &QAction::triggered, this, [this, file] { open(file); });
    }
    recent->addSeparator();
    recent->addAction(tr("Clear history"), this, [this] {
        settings.remove("files");
        settings.remove("positions");
        settings.sync();
    });
}
void Window::leave(Action next) {
    if (locked)
        return;
    if (!dirty()) {
        next();
        return;
    }
    QMessageBox box(QMessageBox::Question, tr("Unsaved changes"),
                    tr("Save an edited copy before continuing?"),
                    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
    box.setInformativeText(tr("The original PDF will stay unchanged."));
    box.setDefaultButton(QMessageBox::Save);
    int result = box.exec();
    if (result == QMessageBox::Save)
        saveAs(next);
    else if (result == QMessageBox::Discard)
        next();
}
void Window::chooseFile() {
    auto file = QFileDialog::getOpenFileName(this, tr("Open PDF"), {},
                                             tr("PDF documents (*.pdf *.PDF);;All files (*)"));
    if (!file.isEmpty())
        open(file);
}
void Window::open(QString file) {
    if (!file.isEmpty())
        leave([this, file] { load(file, remembered(file)); });
}
void Window::load(QString file, int page, Pass password) {
    begin(tr("Opening PDF…"));
    auto id = version + 1;
    worker.run(
        [file, password, page, id](Worker::File& doc, const Cancel& stop) {
            auto next = std::make_unique<Document>(file.toStdWString(), password.get());
            return commit(doc, std::move(next), id, page, 0, stop);
        },
        [this, id](Snapshot result) {
            remember();
            version = id;
            info = result.info;
            draft.clear();
            saved.clear();
            redoStack.clear();
            setEditing(false);
            resetSearch();
            query->clear();
            findbar->hide();
            cmd("find")->setChecked(false);
            stack->setCurrentIndex(1);
            canvas->reset(version, info, result.page, result.size, std::move(result.preview));
            sidebar->reset();
            remember();
            finish();
            if (info.hasForms)
                say(tr("This viewer displays form fields. Filling forms is unavailable."));
        },
        [this, file, page, retry = bool(password)](Failure error) {
            if (!error.password) {
                failed(error);
                return;
            }
            finish();
            QInputDialog dialog(this);
            dialog.setWindowTitle(tr("Password required"));
            dialog.setLabelText(retry ? tr("Incorrect password. Try again.")
                                      : tr("Enter the password to open this PDF."));
            dialog.setTextEchoMode(QLineEdit::Password);
            if (auto* field = dialog.findChild<QLineEdit*>())
                field->setMaxLength(256);
            if (dialog.exec() != QDialog::Accepted)
                return;
            auto text = dialog.textValue();
            dialog.setTextValue({});
            auto pass = std::make_shared<Password>();
            text.truncate(256);
            text.toWCharArray(pass->wide.data());
            text.fill(QChar{});
            load(file, page, pass);
        });
}
void Window::closeFile() {
    remember();
    worker.discard();
    worker.run(
        [](Worker::File& doc, const Cancel&) {
            doc.reset();
            return true;
        },
        [](bool) {}, [](Failure) {});
    info = {};
    draft.clear();
    saved.clear();
    redoStack.clear();
    resetSearch();
    query->clear();
    findbar->hide();
    cmd("find")->setChecked(false);
    stack->setCurrentIndex(0);
    canvas->reset(++version, info, 0, {}, {});
    setEditing(false);
    sidebar->reset();
    updateTitle();
    updateControls();
}
void Window::saveAs(Action next) {
    if (!ready())
        return;
    QFileInfo src(path());
    auto suffix = draft.empty() ? tr(" - copy.pdf") : tr(" - edited.pdf");
    auto suggested = src.dir().filePath(src.completeBaseName() + suffix);
    auto file = QFileDialog::getSaveFileName(this, tr("Save a copy"), suggested, tr("PDF documents (*.pdf)"),
                                             nullptr, QFileDialog::DontConfirmOverwrite);
    if (file.isEmpty())
        return;
    if (!file.endsWith(".pdf", Qt::CaseInsensitive))
        file += ".pdf";
    if (QFileInfo(file) == src) {
        warn(tr("Choose a different file. The original PDF stays unchanged."));
        return;
    }
    bool replace = QFileInfo::exists(file);
    if (!replace || confirmReplacement(this, file))
        save(file, replace, next);
}
void Window::save(QString file, bool replace, Action next) {
    if (!ready())
        return;
    begin(tr("Saving a copy…"));
    worker.run(
        [file, replace, edited = !draft.empty()](Worker::File& doc, const Cancel& stop) {
            if (edited)
                doc->saveEdited(file.toStdWString(), replace, stop);
            else
                copyPdf(*doc->info().source, file.toStdWString(), replace, stop);
            return file;
        },
        [this, next](QString name) {
            saved = draft;
            finish();
            say(tr("Saved %1").arg(QFileInfo(name).fileName()));
            if (next)
                next();
        },
        [this](Failure f) { failed(f); });
}
void Window::change(Edit edit) {
    if (!ready() || !info.canEdit || edit.page < 0 || edit.page >= info.pages)
        return;
    auto next = draft;
    auto page = edit.page;
    bool preserve = edit.kind != EditKind::Rotate && edit.kind != EditKind::DeletePage;
    next.push_back(std::make_shared<const Edit>(std::move(edit)));
    revise(std::move(next), {}, page, preserve);
}
void Window::undo(bool forward) {
    auto next = draft, redo = redoStack;
    auto& from = forward ? redo : next;
    auto& to = forward ? next : redo;
    if (!ready() || from.empty())
        return;
    auto op = from.back();
    to.push_back(op);
    from.pop_back();
    revise(std::move(next), std::move(redo), op->page,
           op->kind != EditKind::Rotate && op->kind != EditKind::DeletePage);
}
void Window::revise(Revision next, Revision redo, int page, bool preserve) {
    begin(tr("Updating page…"));
    auto id = version + 1;
    auto rotation = canvas->pages.opts.rotation;
    worker.run(
        [next, id, page, rotation](Worker::File& doc, const Cancel& stop) {
            auto candidate = doc->revised(next, stop);
            return commit(doc, std::move(candidate), id, page, rotation, stop);
        },
        [this, id, next, redo, preserve, rotation](Snapshot result) {
            version = id;
            info = result.info;
            bool added = next.size() > draft.size();
            draft = next;
            redoStack = redo;
            resetSearch();
            canvas->reset(version, info, result.page, result.size, std::move(result.preview), preserve);
            if (added)
                canvas->reselectMoved(*next.back());
            if (!preserve && rotation)
                canvas->rotateView(rotation);
            sidebar->reset();
            finish();
        },
        [this](Failure f) { failed(f); });
}
void Window::print() {
    if (!ready() || !info.canPrint)
        return;
    auto printer = std::make_shared<QPrinter>(QPrinter::HighResolution);
    printer->setDocName(QFileInfo(path()).fileName());
    QPrintDialog dialog(printer.get(), this);
    dialog.setMinMax(1, info.pages);
    dialog.setOption(QAbstractPrintDialog::PrintCurrentPage);
    dialog.setOption(QAbstractPrintDialog::PrintPageRange);
    dialog.setOption(QAbstractPrintDialog::PrintSelection, false);
    auto options = new QWidget;
    auto* layout = new QVBoxLayout(options);
    auto* actual = new QCheckBox(tr("Print at actual size"));
    layout->addWidget(actual);
    layout->addWidget(new QLabel(tr("Larger pages will be cropped. Leave unchecked to fit the paper.")));
    layout->addStretch();
    options->setWindowTitle(tr("Scaling"));
    dialog.setOptionTabs({options});
    if (dialog.exec() != QDialog::Accepted)
        return;
    startPrint(printer, actual->isChecked());
}
void Window::startPrint(std::shared_ptr<QPrinter> printer, bool actualSize) {
    if (!ready() || !info.canPrint)
        return;
    auto output = printer->outputFileName();
    bool replace = !output.isEmpty() && QFileInfo::exists(output);
    if (replace && QFileInfo(output) == QFileInfo(path())) {
        warn(tr("Choose a different file. The original PDF stays unchanged."));
        return;
    }
    begin(tr("Printing…"));
    auto progress = [this](int n, int total) {
        QMetaObject::invokeMethod(
            this, [this, n, total] { hint->setText(tr("Printing page %1 of %2…").arg(n).arg(total)); },
            Qt::QueuedConnection);
    };
    worker.run(
        [printer, current = canvas->pages.page, replace, actualSize, progress](Worker::File& doc,
                                                                               const Cancel& stop) {
            return printDocument(*doc, *printer, current, replace, actualSize, stop, progress);
        },
        [this, printer, output](int pages) {
            finish();
            say(output.isEmpty() ? tr("Sent %1 page(s) to the printer.").arg(pages)
                                 : tr("Printed to %1").arg(QFileInfo(output).fileName()));
        },
        [this, printer](Failure f) { failed(f); });
}
} // namespace viewer
