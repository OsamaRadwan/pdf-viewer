#include "window.h"
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QMenuBar>
#include <QMessageBox>
#include <QProcess>
#include <QShortcut>
#include <QToolButton>

namespace viewer {
QAction* Window::command(QString name, QString label, QString key, Action handler, std::optional<Icon> glyph,
                         bool toggle) {
    auto* action = new QAction(std::move(label), this);
    action->setObjectName(name);
    if (glyph)
        action->setIcon(icon(*glyph));
    if (!key.isEmpty())
        action->setShortcut(QKeySequence(key));
    action->setCheckable(toggle);
    action->setToolTip(action->text().remove('&') + (key.isEmpty() ? QString() : "  (" + key + ")"));
    connect(action, &QAction::triggered, this, [handler] { handler(); });
    commands.insert(name, action);
    addAction(action);
    return action;
}
void Window::createMenus() {
    auto* file = menuBar()->addMenu(tr("&File"));
    file->addAction(command(
        "open", tr("&Open PDF…"), "Ctrl+O", [this] { chooseFile(); }, Icon::Open));
    file->addAction(command("new", tr("New &window"), "Ctrl+N", [this] {
        if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), {}))
            warn(tr("Could not open a new window."));
    }));
    recent = file->addMenu(tr("Open &recent"));
    connect(recent, &QMenu::aboutToShow, this, &Window::recents);
    file->addAction(command("reload", tr("&Reload"), "F5",
                            [this] { leave([this] { load(path(), canvas->pages.page); }); }));
    file->addSeparator();
    auto* saveAction = command(
        "save", tr("&Save a copy…"), "Ctrl+S", [this] { saveAs(); }, Icon::Save);
    saveAction->setShortcuts({QKeySequence("Ctrl+S"), QKeySequence("Ctrl+Shift+S")});
    file->addAction(saveAction);
    file->addAction(command(
        "print", tr("&Print…"), "Ctrl+P", [this] { print(); }, Icon::Print));
    file->addAction(command("info", tr("File &information"), "Alt+Return", [this] { information(); }));
    file->addSeparator();
    file->addAction(
        command("close", tr("&Close document"), "Ctrl+W", [this] { leave([this] { closeFile(); }); }));
    file->addAction(command("quit", tr("E&xit"), "Ctrl+Q", [this] { close(); }));

    auto* edit = menuBar()->addMenu(tr("&Edit"));
    edit->addAction(command(
        "edit", tr("Edit PDF"), "Ctrl+E", [this] { setEditing(!editing); }, Icon::Edit, true));
    edit->addAction(command(
        "undo", tr("Undo"), "Ctrl+Z", [this] { undo(false); }, Icon::Undo));
    edit->addAction(command(
        "redo", tr("Redo"), "Ctrl+Y", [this] { undo(true); }, Icon::Redo));
    cmd("redo")->setShortcuts({QKeySequence("Ctrl+Y"), QKeySequence("Ctrl+Shift+Z")});
    edit->addSeparator();
    edit->addAction(command("copy", tr("&Copy"), "Ctrl+C", [this] { copy(); }));
    edit->addAction(command("select", tr("Select page text"), "Ctrl+A", [this] {
        if (editing)
            setEditing(false);
        mode(Tool::Select);
        canvas->selectPage();
    }));
    edit->addAction(command("text", tr("Read page text…"), "", [this] { pageText(); }));
    edit->addSeparator();
    edit->addAction(command(
        "find", tr("&Find"), "Ctrl+F", [this] { showFind(); }, Icon::Search, true));
    edit->addAction(command(
        "nextMatch", tr("Find next"), "F3", [this] { find(false); }, Icon::Next));
    edit->addAction(command(
        "prevMatch", tr("Find previous"), "Shift+F3", [this] { find(true); }, Icon::Previous));
    edit->addSeparator();
    auto* group = new QActionGroup(this);
    auto tool = [&](QString name, QString title, Tool type, Icon glyph) {
        auto* action = command(
            name, title, {},
            [this, type] {
                if (!editing)
                    setEditing(true);
                mode(type);
            },
            glyph, true);
        group->addAction(action);
        edit->addAction(action);
    };
    tool("pick", tr("Select"), Tool::Pick, Icon::Pick);
    tool("add", tr("Add text"), Tool::Add, Icon::Add);
    tool("highlight", tr("Highlight"), Tool::Highlight, Icon::Highlight);
    tool("pen", tr("Draw"), Tool::Pen, Icon::Pen);
    edit->addAction(command(
        "color", tr("Color…"), {}, [this] { chooseColor(); }, Icon::Color));
    edit->addAction(command(
        "change", tr("Change text…"), {}, [this] { type(canvas->selectedPage, {}, canvas->selected); },
        Icon::Change));
    edit->addAction(command(
        "remove", tr("Remove object"), "Delete", [this] { removeObject(); }, Icon::Delete));
    edit->addAction(command(
        "rotatePage", tr("Rotate page"), {},
        [this] {
            change({EditKind::Rotate, canvas->pages.page});
        },
        Icon::Rotate));
    edit->addAction(command(
        "deletePage", tr("Delete page…"), {}, [this] { deletePage(); }, Icon::Delete));
    command(
        "done", tr("Done"), {}, [this] { setEditing(false); }, Icon::Close);
    command("nextObject", tr("Next object"), "F6", [this] { canvas->cycle(1); });
    command("prevObject", tr("Previous object"), "Shift+F6", [this] { canvas->cycle(-1); });

    auto* view = menuBar()->addMenu(tr("&View"));
    view->addAction(command(
        "panel", tr("Pages and bookmarks"), "F4", [this] { showPanel(); }, Icon::Panel, true));
    view->addAction(command(
        "hand", tr("Hand tool"), "H",
        [this] {
            if (editing)
                setEditing(false);
            mode(canvas->tool == Tool::Hand ? Tool::Select : Tool::Hand);
        },
        Icon::Hand, true));
    auto* scroll = command(
        "continuous", tr("Continuous scrolling"), {},
        [this] {
            canvas->continuous(cmd("continuous")->isChecked());
            settings.setValue("continuous", canvas->pages.opts.continuous);
        },
        {}, true);
    scroll->setChecked(canvas->pages.opts.continuous);
    view->addAction(scroll);
    view->addSeparator();
    view->addAction(command(
        "in", tr("Zoom in"), "Ctrl++", [this] { zoomBy(1.2); }, Icon::Plus));
    cmd("in")->setShortcuts({QKeySequence("Ctrl++"), QKeySequence("Ctrl+=")});
    view->addAction(command(
        "out", tr("Zoom out"), "Ctrl+-", [this] { zoomBy(1 / 1.2); }, Icon::Minus));
    view->addAction(command(
        "fit", tr("Fit page"), "Ctrl+0", [this] { canvas->setZoom(Fit::Page); }, Icon::FitPage, true));
    view->addAction(command("actual", tr("Actual size"), "Ctrl+1", [this] { canvas->setZoom(Fit::Manual); }));
    view->addAction(command(
        "width", tr("Fit width"), "Ctrl+2", [this] { canvas->setZoom(Fit::Width); }, Icon::FitWidth, true));
    view->addAction(command(
        "rotate", tr("Rotate view clockwise"), "Ctrl+R", [this] { canvas->rotateView(1); }, Icon::Rotate));
    view->addAction(command("counter", tr("Rotate view counterclockwise"), "Ctrl+Shift+R",
                            [this] { canvas->rotateView(-1); }));
    view->addAction(command(
        "fullscreen", tr("Full screen"), "F11", [this] { toggleFullscreen(); }, {}, true));
    view->addSeparator();
    auto* colorMenu = view->addMenu(tr("Appearance"));
    auto* colors = new QActionGroup(this);
    auto appearance = [&](QString id, QString label, Theme::Mode mode) {
        auto* a = command(
            id, label, {},
            [this, mode] {
                settings.setValue("theme", int(mode));
                theme.set(mode);
            },
            {}, true);
        colors->addAction(a);
        colorMenu->addAction(a);
        a->setChecked(theme.mode() == mode);
    };
    appearance("system", tr("Follow desktop"), Theme::System);
    appearance("light", tr("Light"), Theme::Light);
    appearance("dark", tr("Dark"), Theme::Dark);

    auto* go = menuBar()->addMenu(tr("&Go"));
    go->addAction(command(
        "prev", tr("Previous page"), "Ctrl+PgUp", [this] { canvas->turnPage(-1); }, Icon::Previous));
    go->addAction(command(
        "next", tr("Next page"), "Ctrl+PgDown", [this] { canvas->turnPage(1); }, Icon::Next));
    go->addAction(command("first", tr("First page"), "Ctrl+Home", [this] { canvas->jump(0); }));
    go->addAction(command("last", tr("Last page"), "Ctrl+End", [this] { canvas->jump(info.pages - 1); }));
    go->addAction(command("page", tr("Go to page…"), "Ctrl+G", [this] {
        pageBox->setFocus();
        pageBox->selectAll();
    }));
    go->addSeparator();
    go->addAction(command("back", tr("Back"), "Alt+Left", [this] { canvas->goHistory(false); }));
    go->addAction(command("forward", tr("Forward"), "Alt+Right", [this] { canvas->goHistory(true); }));
    auto* helpMenu = menuBar()->addMenu(tr("&Help"));
    helpMenu->addAction(command("help", tr("Keyboard shortcuts"), "F1", [this] { help(); }));
    helpMenu->addAction(command("about", tr("About PDF Viewer"), {}, [this] {
        QMessageBox::about(this, tr("About PDF Viewer"),
                           tr("PDF Viewer %1 for Linux\n\nBuilt with Qt %2 and PDFium 8206.\nLocal documents "
                              "stay on this computer.")
                               .arg(qApp->applicationVersion(), qVersion()));
    }));
    command("escape", tr("Cancel"), "Escape", [this] { escape(); });
    command(
        "endFind", tr("Close search"), {},
        [this] {
            findbar->hide();
            cmd("find")->setChecked(false);
            resetSearch();
            canvas->setFocus();
        },
        Icon::Close);
}
void Window::createBars() {
    auto make = [&](QString name, QString label) {
        auto* bar = new QToolBar(label, this);
        bar->setObjectName(name);
        bar->setMovable(false);
        bar->setFloatable(false);
        bar->setIconSize({20, 20});
        bar->setContextMenuPolicy(Qt::PreventContextMenu);
        addToolBar(bar);
        return bar;
    };
    auto row = [&](QToolBar* bar, std::initializer_list<const char*> ids) {
        for (auto name : ids) {
            if (!*name)
                bar->addSeparator();
            else
                bar->addAction(cmd(name));
        }
    };
    auto input = [&](QToolBar* bar, QString name, QString label, int width) {
        auto* field = new QLineEdit(bar);
        field->setObjectName(name);
        field->setAccessibleName(label);
        field->setToolTip(label);
        field->setFixedWidth(width);
        field->setAlignment(Qt::AlignCenter);
        bar->addWidget(field);
        return field;
    };
    toolbar = make("navigation", tr("Document controls"));
    row(toolbar, {"open", "save", "print", "", "panel", "", "prev"});
    pageBox = input(toolbar, "pageNumber", tr("Page number"), 55);
    pageBox->setMaxLength(7);
    pageCount = new QLabel;
    toolbar->addWidget(pageCount);
    row(toolbar, {"next", "", "out"});
    zoomBox = input(toolbar, "zoom", tr("Zoom percentage"), 68);
    zoomBox->setMaxLength(9);
    row(toolbar, {"in", "", "fit", "width", "rotate", "", "hand", "find"});
    auto spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(spacer);
    row(toolbar, {"edit"});
    auto* toggle = qobject_cast<QToolButton*>(toolbar->widgetForAction(cmd("edit")));
    toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connect(pageBox, &QLineEdit::returnPressed, this, [this] {
        if (auto number = pageNumber(pageBox->text().toStdWString(), info.pages))
            canvas->jump(*number - 1);
        else
            say(tr("Enter a page number between 1 and %1.").arg(info.pages));
        canvas->setFocus();
    });
    connect(zoomBox, &QLineEdit::returnPressed, this, [this] {
        if (auto value = zoomValue(zoomBox->text().toStdWString()))
            canvas->setZoom(Fit::Manual, *value);
        else
            say(tr("Enter a zoom between 25% and 800%."));
        canvas->setFocus();
    });
    for (auto* box : {pageBox, zoomBox})
        connect(
            box, &QLineEdit::editingFinished, this, [this] { updateControls(); }, Qt::QueuedConnection);

    addToolBarBreak();
    tools = make("editing", tr("Editing tools"));
    tools->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    row(tools, {"pick", "add", "highlight", "pen", "color"});
    stroke = new QDoubleSpinBox;
    stroke->setObjectName("penWidth");
    stroke->setAccessibleName(tr("Pen width in points"));
    stroke->setRange(.25, 48);
    stroke->setSingleStep(.5);
    stroke->setValue(canvas->thickness);
    stroke->setSuffix(" pt");
    penWidth = tools->addWidget(stroke);
    connect(stroke, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { canvas->thickness = float(value); });
    row(tools, {"", "change", "remove", "", "rotatePage", "deletePage", "", "undo", "redo", "done"});
    for (auto key : {"undo", "redo", "color", "remove"})
        qobject_cast<QToolButton*>(tools->widgetForAction(cmd(key)))
            ->setToolButtonStyle(Qt::ToolButtonIconOnly);
    tools->hide();

    addToolBarBreak();
    findbar = make("search", tr("Find text"));
    query = input(findbar, "query", tr("Find text"), 220);
    query->setAlignment(Qt::AlignLeft);
    query->setPlaceholderText(tr("Find in document"));
    query->setMaxLength(1024);
    query->setClearButtonEnabled(true);
    row(findbar, {"prevMatch", "nextMatch"});
    findbar->addWidget(matchCase = new QCheckBox(tr("Match case")));
    matchCase->setObjectName("matchCase");
    findbar->addWidget(findLabel = new QLabel);
    findLabel->setMinimumWidth(100);
    row(findbar, {"endFind"});
    connect(query, &QLineEdit::textChanged, this, &Window::resetSearch);
    connect(matchCase, &QCheckBox::toggled, this, &Window::resetSearch);
    connect(query, &QLineEdit::returnPressed, this,
            [this] { find(QApplication::keyboardModifiers() & Qt::ShiftModifier); });
    findbar->hide();
}
void Window::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    if (tools)
        arrangeTools();
}
void Window::arrangeTools() {
    // Keep Done and both history controls within reach on a laptop display.
    auto showLabel = [&](QToolBar* bar, const char* name, int minimum) {
        if (auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(cmd(name))))
            button->setToolButtonStyle(width() >= minimum ? Qt::ToolButtonTextBesideIcon
                                                          : Qt::ToolButtonIconOnly);
    };
    showLabel(toolbar, "edit", 860);
    for (auto key : {"pick", "add", "highlight", "pen"})
        showLabel(tools, key, 840);
    for (auto key : {"change", "rotatePage", "deletePage"})
        showLabel(tools, key, 1090);
    showLabel(tools, "done", 650);
    penWidth->setVisible(canvas->tool == Tool::Pen);
    cmd("color")->setVisible(canvas->tool == Tool::Pen || canvas->tool == Tool::Highlight);
    cmd("change")->setVisible(canvas->tool == Tool::Pick);
    cmd("remove")->setVisible(canvas->tool == Tool::Pick);
}
} // namespace viewer
