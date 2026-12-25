#pragma once
#include "sidebar.h"
#include "theme.h"
#include <QAction>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QPrinter>
#include <QSettings>
#include <QStackedWidget>
#include <QToolBar>

namespace viewer {
class GuiTests;
class Window : public QMainWindow {
    Q_OBJECT
    friend class GuiTests;
    using Action = std::function<void()>;
    using Pass = std::shared_ptr<Password>;
    QSettings settings;
    Theme theme;
    Worker worker;
    DocumentInfo info;
    Id version{};
    Revision draft, redoStack, saved;
    bool locked{}, scheduled{}, editing{}, closing{}, priorMax{};
    QHash<QString, QAction*> commands;
    QStackedWidget* stack;
    Canvas* canvas;
    Sidebar* sidebar;
    QMenu* recent;
    QToolBar* toolbar;
    QToolBar* tools{};
    QAction* penWidth;
    QToolBar* findbar;
    QLineEdit *pageBox, *zoomBox, *query;
    QCheckBox* matchCase;
    QLabel *pageCount, *findLabel, *hint, *status;
    QPushButton* cancel;
    QDoubleSpinBox* stroke;
    struct Search {
        Id serial{};
        FindRequest request;
        int start{}, visited{}, boundary = -1;
        bool active{}, skipped{};
    } search;
    bool ready() const { return info.pages && !locked; }
    bool dirty() const { return draft != saved && !draft.empty(); }
    QString path() const { return info.source ? QString::fromStdWString(info.source->path) : QString{}; }
    QAction* command(QString name, QString label, QString key, Action handler, std::optional<Icon> glyph = {},
                     bool toggle = false);
    QAction* cmd(const QString& name) const { return commands.value(name); }
    void createMenus();
    void createBars();
    void arrangeTools();
    QWidget* welcome();
    void updateControls();
    void updateSelection();
    void updateTitle();
    void say(QString text);
    void warn(QString text);
    void schedule();
    void begin(QString message);
    void finish();
    void failed(Failure error);
    void remember();
    int remembered(const QString& file) const;
    void recents();
    void leave(Action next);
    void chooseFile();
    void load(QString file, int page, Pass password = {});
    void closeFile();
    void saveAs(Action next = {});
    void save(QString file, bool replace, Action next = {});
    void print();
    void startPrint(std::shared_ptr<QPrinter> printer, bool actualSize);
    void information();
    void pageText();
    void help();
    void toggleFullscreen();
    void escape();
    void follow(Destination target);
    void find(bool backwards);
    void searchNext();
    void resetSearch();
    void showFind();
    void setEditing(bool enabled);
    void mode(Tool mode);
    void chooseColor();
    void type(int page, Point where, Element target);
    void textDialog(Edit edit);
    void removeObject();
    void deletePage();
    void change(Edit edit);
    void revise(Revision next, Revision redo, int page, bool preserve);
    void undo(bool forward);
    void zoomBy(double factor);
    void showPanel();
    void copy();

  protected:
    void resizeEvent(QResizeEvent*) override;
    void closeEvent(QCloseEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;

  public:
    Window();
    void open(QString file);
};
} // namespace viewer
