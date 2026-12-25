#pragma once
#include "canvas.h"
#include <QListView>
#include <QTabWidget>
#include <QTreeWidget>
#include <map>

namespace viewer {
class PageList;
class Sidebar : public QTabWidget {
    Q_OBJECT
    Worker& worker;
    Canvas& canvas;
    QListView* pages;
    PageList* model;
    QTreeWidget* outline;
    Cache thumbs{thumbBudget};
    std::vector<Tile> failed;
    std::map<int, Destination> targets;
    std::deque<QTreeWidgetItem*> branches;
    Tile tile(int index) const;
    bool readBranch();

  public:
    Sidebar(Worker& worker, Canvas& canvas, QWidget* parent = nullptr);
    void reset();
    void sync();
    bool request();
    void thumbnail(QPainter& painter, QRect rect, int index);

  Q_SIGNALS:
    void demand();
    void follow(pdf::Destination target);
    void message(QString text);
};
} // namespace viewer
