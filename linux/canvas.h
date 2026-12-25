#pragma once
#include "worker.h"
#include <QAbstractScrollArea>
#include <QColor>
#include <QImage>

namespace viewer {
using namespace pdf;

inline QImage imageOf(const Raster& r) {
    return {reinterpret_cast<const uchar*>(r.pixels.get()), r.tile.clip.w, r.tile.clip.h,
            QImage::Format_RGB32};
}
inline QColor colorOf(EditColor c) {
    return QColor(GetRValue(c), GetGValue(c), GetBValue(c));
}
inline EditColor colorOf(QColor c) {
    return RGB(c.red(), c.green(), c.blue());
}

enum class Tool { Select, Hand, Pick, Add, Highlight, Pen };

class Canvas : public QAbstractScrollArea {
    Q_OBJECT
  public:
    explicit Canvas(Worker& worker, QWidget* parent = nullptr);
    Layout pages;
    History history;
    Id id{};
    Tool tool = Tool::Select;
    QColor pen{0, 98, 194}, marker{255, 213, 45};
    float thickness = 2;
    std::unique_ptr<Match> match;
    Element selected;
    int selectedPage = -1;
    Point center() const { return {pages.width * .5, pages.height * .5}; }
    double zoom() const { return pages.count() ? pages.frame(pages.page).zoom : pages.opts.zoom; }
    double scaleFactor() const { return scale; }
    size_t cached() const { return cache.size(); }
    bool readyAt(int page) const { return details.page == page; }
    void reset(Id version, const DocumentInfo& info, int page, Size size, std::unique_ptr<Raster> preview,
               bool preserve = false);
    void setTool(Tool mode);
    void setZoom(Fit fit, double zoom = 1, std::optional<Point> anchor = {});
    void rotateView(int turns);
    void continuous(bool enabled);
    void jump(int index, bool remember = true);
    void goTo(Position position, Point at, bool remember = true);
    void goHistory(bool forward);
    void turnPage(int direction);
    void cancelGesture();
    void clearSelection();
    void selectPage();
    bool hasSelection() const;
    QString selection() const;
    void cycle(int by);
    void nudge(int dx, int dy);
    void reselectMoved(const Edit& move);
    bool loadVisible();
    bool measure(int page);
    void sync();

  Q_SIGNALS:
    void changed();
    void message(QString text);
    void follow(pdf::Destination target);
    void revise(pdf::Edit change);
    void typeText(int page, pdf::Point where, pdf::Element target);
    void selectionChanged();

  protected:
    void paintEvent(QPaintEvent*) override;
    bool event(QEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void scrollContentsBy(int, int) override;

  private:
    Worker& worker;
    Cache cache{pageBudget};
    std::optional<Tile> preview;
    bool canCopy{}, adjusting{};
    double scale = 1;
    std::vector<Tile> failed;
    struct Details {
        int page = -1;
        std::unique_ptr<PageText> text;
        std::vector<Link> links;
        std::vector<Element> objects;
        QString error;
    } details;
    int requested = -1, first = -1, last = -1, step{};
    bool selectPending{};
    Element moved;
    enum class Drag { None, Pan, Select, Object, Highlight, Ink, Link } drag{};
    Point start{}, initialScroll{};
    Edit draft;
    Destination link;
    std::optional<std::pair<Position, Point>> destination;
    bool pendingJump{};
    double units(double extent) const;
    void resizeLayout();
    void scroll(double x, double y);
    bool readDetails(int page);
    void overlay(QPainter& painter, int index);
    Point local(QPointF p) const { return {p.x() * scale, p.y() * scale}; }
    int letter(int page, Point uv, double tolerance) const;
    Element elementAt(int page, Point uv) const;
    Destination linkAt(int page, Point uv) const;
};
} // namespace viewer
