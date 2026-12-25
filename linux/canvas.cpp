#include "canvas.h"
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QWheelEvent>

namespace viewer {
namespace {
QPointF point(Point p) {
    return {p.x, p.y};
}
QRectF bounds(PageFrame frame, Box box, int rotation) {
    return QRectF(point(frame.device({box.left, box.top}, rotation)),
                  point(frame.device({box.right, box.bottom}, rotation)))
        .normalized();
}
} // namespace

Canvas::Canvas(Worker& worker, QWidget* parent) : QAbstractScrollArea(parent), worker(worker) {
    setObjectName("canvas");
    setAccessibleName("Document");
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setMouseTracking(true);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
}
void Canvas::reset(Id version, const DocumentInfo& info, int page, Size size, std::unique_ptr<Raster> initial,
                   bool preserve) {
    auto old = pages.anchor(center());
    id = version;
    canCopy = info.canCopy;
    cache.clear();
    failed.clear();
    preview.reset();
    if (initial) {
        preview = initial->tile;
        cache.put(std::move(initial));
    }
    clearSelection();
    match.reset();
    details = {};
    requested = -1;
    destination.reset();
    history.clear();
    if (!preserve)
        pages.opts.rotation = 0;
    pages.reset(info.pages, page, size);
    if (preserve && old.page == page)
        pages.restore(old, center());
    resizeLayout();
}
void Canvas::setTool(Tool mode) {
    cancelGesture();
    clearSelection();
    details = {};
    requested = -1;
    tool = mode;
    viewport()->setCursor(tool == Tool::Hand ? Qt::OpenHandCursor : Qt::ArrowCursor);
    sync();
}
double Canvas::units(double extent) const {
    // Qt sliders use int even for a million oversized sheets.
    return std::max(1., extent / 1'000'000'000.);
}
void Canvas::sync() {
    auto [begin, end] = pages.visible();
    if (selectedPage >= 0 && (selectedPage < begin || selectedPage > end))
        clearSelection();
    else if (selected.valid()) {
        auto f = pages.frame(selectedPage);
        auto onPaper = bounds(f, selected.bounds, pages.opts.rotation)
                           .intersected(QRectF(f.left, f.top, f.width, f.height));
        if (!onPaper.intersects(QRectF(0, 0, pages.width, pages.height)))
            clearSelection();
    }
    adjusting = true;
    auto bar = [&](QScrollBar* b, double extent, int visible, double value) {
        auto step = units(extent);
        b->setRange(0, qRound(extent / step));
        b->setSingleStep(std::max(1, qRound(44 * scale / step)));
        b->setPageStep(std::max(1, qRound(visible / step)));
        b->setValue(qRound(value / step));
    };
    bar(horizontalScrollBar(), pages.maxX(), pages.width, pages.x);
    bar(verticalScrollBar(), pages.maxY(), pages.height, pages.y);
    adjusting = false;
    viewport()->update();
    Q_EMIT changed();
}
void Canvas::resizeLayout() {
    auto anchor = pages.anchor(center());
    // A complete set of visible tiles must fit in the bounded LRU even on a
    // large HiDPI desktop. Leave room for the partially visible edge tiles.
    double w = std::max(1, viewport()->width()), h = std::max(1, viewport()->height());
    scale = devicePixelRatioF();
    constexpr double overhang = 2 * tileSize;
    while ((w * scale + overhang) * (h * scale + overhang) * sizeof(uint32_t) > pageBudget - 4 * MiB)
        scale *= .9;
    pages.opts.dpi = std::max(1, qRound(96 * scale));
    pages.width = qRound(w * scale);
    pages.height = qRound(h * scale);
    pages.reflow();
    pages.restore(anchor, center());
    sync();
}
bool Canvas::event(QEvent* event) {
    bool result = QAbstractScrollArea::event(event);
    if (event->type() == QEvent::ScreenChangeInternal)
        resizeLayout();
    return result;
}
void Canvas::resizeEvent(QResizeEvent* event) {
    QAbstractScrollArea::resizeEvent(event);
    resizeLayout();
}
void Canvas::scrollContentsBy(int, int) {
    if (!adjusting)
        scroll(horizontalScrollBar()->value() * units(pages.maxX()),
               verticalScrollBar()->value() * units(pages.maxY()));
}
void Canvas::scroll(double x, double y) {
    destination.reset();
    requested = -1;
    pages.scroll(x, y);
    sync();
}
void Canvas::setZoom(Fit fit, double zoom, std::optional<Point> anchor) {
    auto at = anchor.value_or(center());
    auto p = pages.anchor(at);
    pages.opts.fit = fit;
    pages.opts.zoom = std::clamp(zoom, .25, 8.);
    pages.reflow();
    pages.restore(p, at);
    sync();
}
void Canvas::rotateView(int turns) {
    auto p = pages.anchor(center());
    pages.opts.rotation = (pages.opts.rotation + turns) & 3;
    pages.reflow();
    pages.restore(p, center());
    sync();
}
void Canvas::continuous(bool enabled) {
    auto p = pages.anchor(center());
    pages.opts.continuous = enabled;
    pages.page = p.page;
    pages.reflow();
    pages.restore(p, center());
    sync();
}
void Canvas::jump(int index, bool remember) {
    if (index < 0 || index >= pages.count())
        return;
    if (selectedPage >= 0 && index != selectedPage)
        clearSelection();
    if (remember && index != pages.page)
        history.push(pages.anchor(center()));
    requested = -1;
    pages.jump(index);
    destination.reset();
    if (!pages.geometry(index).known) {
        destination.emplace(Position{index, {}}, center());
        pendingJump = true;
    }
    sync();
}
void Canvas::goTo(Position position, Point at, bool remember) {
    if (position.page < 0 || position.page >= pages.count())
        return;
    if (selectedPage >= 0 && position.page != selectedPage)
        clearSelection();
    requested = -1;
    if (remember)
        history.push(pages.anchor(center()));
    pages.restore(position, at);
    destination.reset();
    if (!pages.geometry(position.page).known) {
        destination.emplace(position, at);
        pendingJump = false;
    }
    sync();
}
void Canvas::goHistory(bool forward) {
    if (auto p = history.move(pages.anchor(center()), forward))
        goTo(*p, center(), false);
}
void Canvas::turnPage(int direction) {
    jump(pages.page + direction);
}

bool Canvas::measure(int index) {
    if (pages.geometry(index).known)
        return false;
    auto measured = [this, index](Size size, bool failed) {
        auto p = pages.anchor(center());
        pages.setSize(index, size, failed);
        pages.reflow();
        if (destination && destination->first.page == index) {
            if (pendingJump)
                pages.jump(index);
            else
                pages.restore(destination->first, destination->second);
            destination.reset();
        } else
            pages.restore(p, center());
        sync();
    };
    worker.run([index](Worker::File& doc, const Cancel&) { return doc->size(index); },
               [measured](Size size) { measured(size, false); },
               [this, measured](Failure f) {
                   measured({}, true);
                   Q_EMIT message(f.message);
               });
    return true;
}
bool Canvas::readDetails(int index) {
    if (details.page == index || (tool != Tool::Select && tool != Tool::Pick))
        return false;
    if (first >= 0) {
        first = last = -1;
        Q_EMIT selectionChanged();
    }
    details = {};
    bool objects = tool == Tool::Pick, copy = canCopy;
    worker.run(
        [index, objects, copy](Worker::File& doc, const Cancel& stop) {
            Details data;
            data.page = index;
            try {
                if (objects)
                    data.objects = doc->elements(index, stop);
                else {
                    data.links = doc->links(index);
                    if (copy)
                        data.text = doc->text(index, true, stop);
                }
            } catch (const Problem& e) {
                if (e.canceled)
                    throw;
                data.error = QString::fromStdWString(e.message);
            }
            return data;
        },
        [this, objects](Details data) {
            if (tool != (objects ? Tool::Pick : Tool::Select))
                return;
            details = std::move(data);
            if (moved.valid() && selectedPage == details.page) {
                // Reacquire from the rebuilt page. Never reuse a stale object
                // index unless type and translated geometry also agree.
                auto expected = std::exchange(moved, {});
                for (auto object : details.objects) {
                    auto a = object.bounds, b = expected.bounds;
                    if (object.index == expected.index && object.image == expected.image &&
                        std::abs(a.left - b.left) < .0001 && std::abs(a.right - b.right) < .0001 &&
                        std::abs(a.top - b.top) < .0001 && std::abs(a.bottom - b.bottom) < .0001) {
                        selected = object;
                        Q_EMIT selectionChanged();
                        break;
                    }
                }
            }
            if (!details.error.isEmpty())
                Q_EMIT message(details.error);
            if (step && details.page == pages.page)
                cycle(std::exchange(step, 0));
            if (selectPending && details.page == pages.page)
                selectPage();
            viewport()->update();
        },
        [this, index](Failure f) {
            details.page = index;
            Q_EMIT message(f.message);
        });
    return true;
}
bool Canvas::loadVisible() {
    if (!pages.count() || !isVisible())
        return false;
    if (destination && measure(destination->first.page))
        return true;
    auto [begin, end] = pages.visible();
    int wanted = requested >= begin && requested <= end ? requested : pages.page;
    if (measure(wanted))
        return true;
    if (drag != Drag::Select && !pages.geometry(wanted).failed && readDetails(wanted))
        return true;
    for (int i = begin; i <= end; ++i) {
        if (measure(i))
            return true;
        if (pages.geometry(i).failed)
            continue;
        for (auto tile : pages.tiles(id, i)) {
            if (cache.get(tile) || std::find(failed.begin(), failed.end(), tile) != failed.end())
                continue;
            worker.run([tile](Worker::File& doc, const Cancel& stop) { return doc->render(tile, stop); },
                       [this](std::unique_ptr<Raster> result) {
                           cache.put(std::move(result));
                           viewport()->update();
                       },
                       [this, tile](Failure f) {
                           if (failed.size() >= 128)
                               failed.erase(failed.begin());
                           failed.push_back(tile);
                           viewport()->update();
                           Q_EMIT message(f.message);
                       });
            return true;
        }
    }
    return false;
}
void Canvas::paintEvent(QPaintEvent*) {
    QPainter painter(viewport());
    bool dark = palette().window().color().lightness() < 128;
    painter.fillRect(viewport()->rect(), dark ? QColor("#181c20") : QColor("#e5e9ed"));
    painter.scale(1 / scale, 1 / scale);
    auto [begin, end] = pages.visible();
    for (int i = begin; i <= end; ++i) {
        auto f = pages.frame(i);
        QRectF page(f.left, f.top, f.width, f.height);
        painter.fillRect(page.translated(0, scale * 2).adjusted(-scale, 0, scale, scale),
                         QColor(0, 0, 0, 22));
        painter.fillRect(page.adjusted(-1, -1, 1, 1), QColor(0, 0, 0, 28));
        painter.fillRect(page, Qt::white);
        if (pages.geometry(i).failed) {
            painter.setPen(Qt::darkGray);
            painter.drawText(page, Qt::AlignCenter, tr("Cannot display page %1").arg(i + 1));
            continue;
        }
        auto visible = pages.tiles(id, i);
        if (preview && preview->page == i && preview->rotation == pages.opts.rotation &&
            std::any_of(visible.begin(), visible.end(), [this](const Tile& t) { return !cache.get(t); })) {
            if (auto* r = cache.get(*preview)) {
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
                painter.drawImage(page, imageOf(*r));
                painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
            }
        }
        for (const auto& tile : visible) {
            QPointF at(f.left + tile.clip.x, f.top + tile.clip.y);
            if (auto r = cache.get(tile))
                painter.drawImage(at, imageOf(*r));
            else if (std::find(failed.begin(), failed.end(), tile) != failed.end()) {
                painter.setPen(Qt::darkRed);
                painter.drawText(QRectF(at, QSizeF(tile.clip.w, tile.clip.h)), Qt::AlignCenter,
                                 tr("Rendering failed"));
            }
        }
        painter.save();
        painter.setClipRect(page);
        overlay(painter, i);
        painter.restore();
    }
}
void Canvas::overlay(QPainter& painter, int i) {
    auto f = pages.frame(i);
    auto r = pages.opts.rotation;
    if (match && match->page == i)
        for (auto box : match->boxes)
            painter.fillRect(bounds(f, box, r), QColor(255, 187, 7, 110));
    if (first >= 0 && last >= 0 && details.page == i && details.text) {
        int high = std::min(int(details.text->boxes.size()) - 1, std::max(first, last));
        for (int j = std::min(first, last); j <= high; ++j)
            painter.fillRect(bounds(f, details.text->boxes[j], r), QColor(30, 128, 225, 90));
    }
    if (selected.valid() && selectedPage == i) {
        auto rect = bounds(f, selected.bounds, r);
        if (drag == Drag::Object)
            rect.translate(point(f.device(draft.to, r)) - point(f.device(draft.from, r)));
        painter.setPen(QPen(QColor("#077e80"), 1.5 * scale));
        painter.setBrush(QColor(3, 140, 142, 24));
        painter.drawRect(rect.adjusted(-2, -2, 2, 2));
    }
    if (i != draft.page)
        return;
    if (drag == Drag::Highlight) {
        auto color = marker;
        color.setAlpha(96);
        painter.fillRect(QRectF(point(f.device(draft.from, r)), point(f.device(draft.to, r))).normalized(),
                         color);
    } else if (drag == Drag::Ink) {
        QPolygonF path;
        for (auto uv : draft.stroke)
            path.append(point(f.device(uv, r)));
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(
            QPen(pen, thickness * f.zoom * pages.opts.dpi / 72., Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(path);
    }
}
} // namespace viewer
