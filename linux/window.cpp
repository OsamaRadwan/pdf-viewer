#include "window.h"
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QScreen>
#include <QSplitter>
#include <QStatusBar>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace viewer {
Window::Window() : theme(Theme::Mode(std::clamp(settings.value("theme", 0).toInt(), 0, 2))) {
    setAcceptDrops(true);
    setMinimumSize(540, 380);
    auto screenSize = screen()->availableGeometry().size();
    resize(QSize(1120, 820).boundedTo(screenSize));
    if (settings.contains("geometry"))
        restoreGeometry(settings.value("geometry").toByteArray());
    canvas = new Canvas(worker);
    canvas->pages.opts.continuous = settings.value("continuous", true).toBool();
    canvas->pages.opts.fit = Fit(std::clamp(settings.value("fit", int(Fit::Page)).toInt(), 0, 2));
    canvas->pages.opts.zoom = std::clamp(settings.value("zoom", 1.).toDouble(), .25, 8.);
    sidebar = new Sidebar(worker, *canvas);
    auto split = new QSplitter;
    split->setChildrenCollapsible(false);
    split->setHandleWidth(1);
    split->addWidget(sidebar);
    split->addWidget(canvas);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({208, 912});
    sidebar->hide();
    createMenus();
    createBars();
    stack = new QStackedWidget;
    stack->addWidget(welcome());
    stack->addWidget(split);
    setCentralWidget(stack);
    hint = new QLabel;
    hint->setTextFormat(Qt::PlainText);
    hint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    status = new QLabel;
    status->setTextFormat(Qt::PlainText);
    statusBar()->addWidget(hint, 1);
    statusBar()->addPermanentWidget(status);
    statusBar()->addPermanentWidget(cancel = new QPushButton(tr("Cancel")));
    cancel->setObjectName("cancel");
    cancel->hide();
    connect(cancel, &QPushButton::clicked, this, [this] { worker.cancel(); });
    connect(canvas, &Canvas::changed, this, [this] {
        updateControls();
        sidebar->sync();
        schedule();
    });
    connect(canvas, &Canvas::selectionChanged, this, &Window::updateSelection);
    connect(canvas, &Canvas::message, this, &Window::say);
    connect(canvas, &Canvas::follow, this, &Window::follow);
    connect(canvas, &Canvas::revise, this, &Window::change);
    connect(canvas, &Canvas::typeText, this, &Window::type);
    connect(sidebar, &Sidebar::follow, this, &Window::follow);
    connect(sidebar, &Sidebar::message, this, &Window::say);
    connect(sidebar, &Sidebar::demand, this, &Window::schedule);
    connect(&worker, &Worker::idle, this, &Window::schedule);
    updateControls();
    updateTitle();
}
QWidget* Window::welcome() {
    auto* page = new QWidget;
    page->setObjectName("welcome");
    auto* box = new QVBoxLayout(page);
    box->setSpacing(12);
    box->addStretch(4);
    auto* logo = new QLabel;
    logo->setPixmap(windowIcon().pixmap(88, 88));
    box->addWidget(logo, 0, Qt::AlignCenter);
    auto* title = new QLabel(tr("PDF Viewer"));
    auto font = title->font();
    font.setPointSize(21);
    font.setWeight(QFont::DemiBold);
    title->setFont(font);
    box->addWidget(title, 0, Qt::AlignCenter);
    box->addWidget(new QLabel(tr("Drop a PDF here to read or edit it.")), 0, Qt::AlignCenter);
    box->addSpacing(8);
    auto* openButton = new QPushButton(tr("Open PDF…"));
    openButton->setObjectName("openButton");
    openButton->setCursor(Qt::PointingHandCursor);
    connect(openButton, &QPushButton::clicked, this, &Window::chooseFile);
    box->addWidget(openButton, 0, Qt::AlignCenter);
    box->addStretch(5);
    return page;
}
void Window::updateTitle() {
    QString title = tr("PDF Viewer");
    if (info.pages)
        title = QFileInfo(path()).fileName() + (dirty() ? " *" : "") + " — " + title;
    setWindowTitle(title);
}
void Window::updateControls() {
    bool available = ready();
    for (auto it = commands.begin(); it != commands.end(); ++it) {
        const auto& k = it.key();
        bool global = k == "open" || k == "new" || k == "quit" || k == "system" || k == "light" ||
                      k == "dark" || k == "about" || k == "help" || k == "fullscreen" || k == "continuous";
        it.value()->setEnabled(k == "escape" || (!locked && (global || info.pages)));
    }
    recent->setEnabled(!locked);
    cmd("edit")->setEnabled(available && info.canEdit);
    cmd("edit")->setToolTip(info.pages && !info.canEdit ? tr("This PDF is read-only.")
                                                        : tr("Edit PDF  (Ctrl+E)"));
    for (auto name : {"pick", "add", "highlight", "pen", "rotatePage"})
        cmd(name)->setEnabled(available && info.canEdit);
    cmd("deletePage")->setEnabled(available && info.canEdit && info.pages > 1);
    cmd("print")->setEnabled(available && info.canPrint);
    cmd("text")->setEnabled(available && info.canCopy);
    cmd("select")->setEnabled(available && info.canCopy);
    cmd("prev")->setEnabled(available && canvas->pages.page > 0);
    cmd("next")->setEnabled(available && canvas->pages.page < info.pages - 1);
    cmd("back")->setEnabled(available && canvas->history.canBack());
    cmd("forward")->setEnabled(available && canvas->history.canForward());
    cmd("undo")->setEnabled(available && !draft.empty());
    cmd("redo")->setEnabled(available && !redoStack.empty());
    cmd("fit")->setChecked(info.pages && canvas->pages.opts.fit == Fit::Page);
    cmd("width")->setChecked(info.pages && canvas->pages.opts.fit == Fit::Width);
    cmd("hand")->setChecked(canvas->tool == Tool::Hand);
    cmd("edit")->setChecked(editing);
    cmd("color")->setEnabled(available && (canvas->tool == Tool::Pen || canvas->tool == Tool::Highlight));
    stroke->setEnabled(available && canvas->tool == Tool::Pen);
    cmd("nextObject")->setEnabled(available && canvas->tool == Tool::Pick);
    cmd("prevObject")->setEnabled(available && canvas->tool == Tool::Pick);
    updateSelection();
    toolbar->setVisible(info.pages != 0);
    pageBox->setEnabled(available);
    zoomBox->setEnabled(available);
    int page = canvas->pages.page + 1;
    if (!pageBox->hasFocus())
        pageBox->setText(QString::number(page));
    pageCount->setText(tr("of %1").arg(info.pages));
    if (!zoomBox->hasFocus())
        zoomBox->setText(QString::number(qRound(canvas->zoom() * 100)) + "%");
    if (locked)
        return;
    if (!info.pages) {
        status->clear();
        hint->setText(tr("Ctrl+O to open a PDF"));
        return;
    }
    QString state = dirty()          ? tr("Unsaved changes")
                    : !info.canEdit  ? tr("Read only")
                    : !draft.empty() ? tr("Copy saved")
                                     : QString{};
    if (!state.isEmpty())
        state += "    ·    ";
    status->setText(state + tr("Page %1 of %2").arg(page).arg(info.pages));
    switch (canvas->tool) {
    case Tool::Pick:
        hint->setText(tr("Double-click text to edit. Drag text or images to move them."));
        break;
    case Tool::Add:
        hint->setText(tr("Click where the new line of text should start."));
        break;
    case Tool::Highlight:
        hint->setText(tr("Drag across the area to highlight."));
        break;
    case Tool::Pen:
        hint->setText(tr("Drag to draw on the page."));
        break;
    case Tool::Hand:
        hint->setText(tr("Drag to pan. Press H to select text."));
        break;
    case Tool::Select:
        hint->setText(info.canCopy ? tr("Drag to select text. Ctrl+F to find.")
                                   : tr("Copying is restricted by this PDF."));
        break;
    }
}
void Window::updateSelection() {
    bool selected = ready() && editing && canvas->selected.valid();
    cmd("remove")->setEnabled(selected);
    cmd("change")->setEnabled(selected && !canvas->selected.image);
    cmd("copy")->setEnabled(ready() && canvas->hasSelection());
}
void Window::say(QString text) {
    if (!text.isEmpty() && !locked)
        statusBar()->showMessage(text, 5500);
}
void Window::warn(QString text) {
    if (text.isEmpty())
        return;
    QMessageBox message(QMessageBox::Warning, tr("PDF Viewer"), {}, QMessageBox::Ok, this);
    message.setTextFormat(Qt::PlainText);
    message.setText(text);
    message.exec();
}
void Window::schedule() {
    if (scheduled || !ready())
        return;
    scheduled = true;
    QTimer::singleShot(0, this, [this] {
        scheduled = false;
        if (!ready() || worker.busy())
            return;
        if (canvas->loadVisible())
            return;
        if (search.active)
            searchNext();
        else
            sidebar->request();
    });
}
void Window::begin(QString message) {
    worker.discard();
    locked = true;
    canvas->cancelGesture();
    stack->setEnabled(false);
    findbar->setEnabled(false);
    statusBar()->clearMessage();
    hint->setText(message);
    status->clear();
    cancel->show();
    updateControls();
}
void Window::finish() {
    locked = false;
    cancel->hide();
    stack->setEnabled(true);
    findbar->setEnabled(true);
    if (info.pages)
        canvas->setFocus();
    updateTitle();
    updateControls();
    schedule();
}
void Window::failed(Failure f) {
    finish();
    if (f.canceled)
        say(tr("Canceled."));
    else
        warn(f.message);
}
void Window::zoomBy(double factor) {
    canvas->setZoom(Fit::Manual, canvas->zoom() * factor);
}
void Window::toggleFullscreen() {
    if (isFullScreen()) {
        if (priorMax)
            showMaximized();
        else
            showNormal();
    } else {
        priorMax = isMaximized();
        showFullScreen();
    }
    cmd("fullscreen")->setChecked(isFullScreen());
}
void Window::escape() {
    if (locked)
        worker.cancel();
    else if (findbar->isVisible())
        cmd("endFind")->trigger();
    else if (canvas->selected.valid() || canvas->hasSelection())
        canvas->clearSelection();
    else if (editing)
        setEditing(false);
    else if (isFullScreen())
        toggleFullscreen();
    else
        canvas->setFocus();
}
void Window::showPanel() {
    sidebar->setVisible(cmd("panel")->isChecked());
    sidebar->sync();
    schedule();
}
void Window::copy() {
    auto text = canvas->selection();
    if (info.canCopy && !text.isEmpty()) {
        QApplication::clipboard()->setText(text);
        say(tr("Text copied."));
    }
}
void Window::follow(Destination dest) {
    if (!ready() || !dest.enabled())
        return;
    if (!dest.url.empty()) {
        if (validWebAddress(dest.url) &&
            !QDesktopServices::openUrl(QUrl(QString::fromStdWString(dest.url), QUrl::StrictMode)))
            say(tr("Could not open the browser."));
        return;
    }
    worker.run([dest](Worker::File& doc, const Cancel&) { return doc->resolve(dest); },
               [this](Position pos) {
                   canvas->goTo(pos, {16, 16});
               },
               [this](Failure f) { say(f.message); });
}
void Window::closeEvent(QCloseEvent* event) {
    if (!closing && (locked || dirty())) {
        event->ignore();
        if (locked) {
            worker.cancel();
            return;
        }
        leave([this] {
            closing = true;
            QTimer::singleShot(0, this, &QWidget::close);
        });
        return;
    }
    remember();
    if (!isFullScreen())
        settings.setValue("geometry", saveGeometry());
    settings.setValue("fit", int(canvas->pages.opts.fit));
    settings.setValue("zoom", canvas->pages.opts.zoom);
    worker.discard();
    event->accept();
}
void Window::dragEnterEvent(QDragEnterEvent* event) {
    auto urls = event->mimeData()->urls();
    if (!locked && urls.size() == 1 && urls.first().isLocalFile())
        event->acceptProposedAction();
}
void Window::dropEvent(QDropEvent* event) {
    auto urls = event->mimeData()->urls();
    if (!locked && urls.size() == 1 && urls.first().isLocalFile()) {
        event->acceptProposedAction();
        open(urls.first().toLocalFile());
    }
}
} // namespace viewer
