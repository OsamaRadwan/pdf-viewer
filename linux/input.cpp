#include "canvas.h"
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>
#include <cwctype>

namespace viewer {
namespace {
Point clipped(Point p) {
    return {std::clamp(p.x, 0., 1.), std::clamp(p.y, 0., 1.)};
}
bool hit(Box b, Point p) {
    return b.left <= p.x && p.x <= b.right && b.top <= p.y && p.y <= b.bottom;
}
} // namespace
int Canvas::letter(int page, Point uv, double tolerance) const {
    if (details.page != page || !details.text)
        return -1;
    auto f = pages.frame(page);
    if (pages.opts.rotation & 1)
        std::swap(f.width, f.height);
    return details.text->nearest(uv, f.width, f.height, tolerance * scale);
}
Element Canvas::elementAt(int page, Point uv) const {
    if (details.page != page)
        return {};
    auto f = pages.frame(page);
    if (pages.opts.rotation & 1)
        std::swap(f.width, f.height);
    Element best;
    double distance = 4 * scale;
    for (auto it = details.objects.rbegin(); it != details.objects.rend(); ++it) {
        auto b = it->bounds;
        if (it->image) {
            if (!best.valid() && hit(b, uv))
                best = *it;
            continue;
        }
        double dx = (uv.x - std::clamp(uv.x, double(b.left), double(b.right))) * f.width;
        double dy = (uv.y - std::clamp(uv.y, double(b.top), double(b.bottom))) * f.height;
        double d = std::hypot(dx, dy);
        if (d < distance) {
            distance = d;
            best = *it;
            if (!d)
                break;
        }
    }
    return best;
}
Destination Canvas::linkAt(int page, Point uv) const {
    if (details.page == page)
        for (const auto& item : details.links)
            if (hit(item.area, uv))
                return item.target;
    return {};
}
void Canvas::cancelGesture() {
    drag = Drag::None;
    draft = {};
    link = {};
    viewport()->update();
}
void Canvas::clearSelection() {
    cancelGesture();
    selectedPage = first = last = -1;
    selected = {};
    moved = {};
    step = 0;
    selectPending = false;
    Q_EMIT selectionChanged();
}
void Canvas::selectPage() {
    if (!canCopy || !pages.count())
        return;
    if (tool != Tool::Select)
        setTool(Tool::Select);
    requested = pages.page;
    selectPending = requested != details.page;
    if (selectPending)
        sync();
    else if (details.text && !details.text->value.empty()) {
        first = 0;
        last = int(details.text->value.size()) - 1;
        viewport()->update();
        Q_EMIT selectionChanged();
    } else
        Q_EMIT message(details.error.isEmpty() ? tr("This page has no selectable text.") : details.error);
}
bool Canvas::hasSelection() const {
    return canCopy && ((details.text && first >= 0 && last >= 0 &&
                        std::max(first, last) < int(details.text->value.size())) ||
                       (match && !match->original.empty()));
}
QString Canvas::selection() const {
    if (!canCopy)
        return {};
    if (details.text && first >= 0 && last >= 0 && std::max(first, last) < int(details.text->value.size()))
        return QString::fromWCharArray(details.text->value.data() + std::min(first, last),
                                       std::abs(first - last) + 1);
    return match ? QString::fromStdWString(match->original) : QString{};
}
void Canvas::cycle(int by) {
    if (tool != Tool::Pick || !pages.count())
        return;
    requested = pages.page;
    if (details.page != requested) {
        step = by;
        sync();
        return;
    }
    auto& list = details.objects;
    if (list.empty()) {
        Q_EMIT message(details.error.isEmpty() ? tr("No editable objects on this page.") : details.error);
        return;
    }
    int n = int(list.size()), pos = by > 0 ? 0 : n - 1;
    if (selectedPage == requested)
        for (int j = 0; j < n; ++j)
            if (list[j].index == selected.index)
                pos = (j + by + n) % n;
    selected = list[pos];
    selectedPage = requested;
    auto b = selected.bounds;
    Point uv{(b.left + b.right) * .5, (b.top + b.bottom) * .5};
    auto at = pages.frame(selectedPage).device(uv, pages.opts.rotation);
    if (at.x < 0 || at.y < 0 || at.x >= pages.width || at.y >= pages.height)
        goTo({selectedPage, uv}, center(), false);
    Q_EMIT message(tr("%1 %2 of %3").arg(selected.image ? tr("Image") : tr("Text")).arg(pos + 1).arg(n));
    Q_EMIT selectionChanged();
    viewport()->update();
}
void Canvas::reselectMoved(const Edit& move) {
    if (tool != Tool::Pick || move.kind != EditKind::Move)
        return;
    requested = selectedPage = move.page;
    moved = move.target;
    auto dx = float(move.to.x - move.from.x), dy = float(move.to.y - move.from.y);
    moved.bounds.left += dx;
    moved.bounds.right += dx;
    moved.bounds.top += dy;
    moved.bounds.bottom += dy;
}
void Canvas::nudge(int dx, int dy) {
    if (tool != Tool::Pick || !selected.valid())
        return;
    auto size = pages.geometry(selectedPage).points.turned(pages.opts.rotation);
    auto to = rotate(Point{.5 + dx / size.w, .5 + dy / size.h}, -pages.opts.rotation);
    Q_EMIT revise({EditKind::Move, selectedPage, selected, {.5, .5}, clipped(to)});
}
void Canvas::wheelEvent(QWheelEvent* event) {
    if (!pages.count())
        return;
    auto delta = event->angleDelta();
    if (event->modifiers() & Qt::ControlModifier) {
        double steps = delta.y() ? delta.y() / 120. : event->pixelDelta().y() / 80.;
        setZoom(Fit::Manual, zoom() * std::pow(1.15, steps), local(event->position()));
    } else {
        QPointF motion = event->pixelDelta().isNull() ? QPointF(delta) * .8 : QPointF(event->pixelDelta());
        if ((event->modifiers() & Qt::ShiftModifier) && motion.y())
            motion = {motion.y(), 0};
        bool next = motion.y() < 0 && pages.y >= pages.maxY();
        bool prev = motion.y() > 0 && !pages.y;
        if (!pages.opts.continuous && (next || prev)) {
            int index = pages.page + (next ? 1 : -1);
            if (index >= 0 && index < pages.count()) {
                jump(index, false);
                if (prev)
                    scroll(pages.x, pages.maxY());
            }
        } else
            scroll(pages.x - motion.x() * scale, pages.y - motion.y() * scale);
    }
    event->accept();
}
void Canvas::keyPressEvent(QKeyEvent* event) {
    if (!pages.count())
        return;
    int key = event->key();
    int dx = (key == Qt::Key_Right) - (key == Qt::Key_Left);
    int dy = (key == Qt::Key_Down) - (key == Qt::Key_Up);
    if (dx || dy) {
        if (tool == Tool::Pick && selected.valid()) {
            int by = event->modifiers() & Qt::ShiftModifier ? 10 : 1;
            nudge(dx * by, dy * by);
        } else if (!pages.opts.continuous && !pages.maxY() && dy)
            turnPage(dy);
        else
            scroll(pages.x + dx * 54 * scale, pages.y + dy * 54 * scale);
    } else if (key == Qt::Key_PageDown || key == Qt::Key_PageUp || key == Qt::Key_Space) {
        int direction =
            key == Qt::Key_PageUp || (key == Qt::Key_Space && (event->modifiers() & Qt::ShiftModifier)) ? -1
                                                                                                        : 1;
        if (pages.opts.fit == Fit::Page ||
            (!pages.opts.continuous && (direction > 0 ? pages.y == pages.maxY() : pages.y == 0)))
            turnPage(direction);
        else
            scroll(pages.x, pages.y + direction * pages.height * .92);
    } else if (key == Qt::Key_Home || key == Qt::Key_End)
        jump(key == Qt::Key_Home ? 0 : pages.count() - 1);
    else if (key == Qt::Key_Return && tool == Tool::Pick && selected.valid() && !selected.image)
        Q_EMIT typeText(selectedPage, {}, selected);
    else {
        QAbstractScrollArea::keyPressEvent(event);
        return;
    }
    event->accept();
}
void Canvas::mousePressEvent(QMouseEvent* event) {
    setFocus();
    start = local(event->position());
    if (event->button() == Qt::BackButton || event->button() == Qt::ForwardButton) {
        goHistory(event->button() == Qt::ForwardButton);
        return;
    }
    if (event->button() == Qt::MiddleButton || (tool == Tool::Hand && event->button() == Qt::LeftButton)) {
        drag = Drag::Pan;
        initialScroll = {pages.x, pages.y};
        viewport()->setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    clearSelection();
    int page = pages.hit(start);
    if (page < 0 || !pages.geometry(page).known || pages.geometry(page).failed)
        return;
    requested = page;
    auto uv = clipped(pages.frame(page).unscaled(start, pages.opts.rotation));
    draft.page = page;
    draft.from = draft.to = uv;
    if (tool == Tool::Add) {
        Q_EMIT typeText(page, uv, {});
    } else if (tool == Tool::Highlight) {
        draft.kind = EditKind::Highlight;
        draft.color = colorOf(marker);
        drag = Drag::Highlight;
    } else if (tool == Tool::Pen) {
        draft.kind = EditKind::Ink;
        draft.color = colorOf(pen);
        draft.thickness = thickness;
        draft.stroke.push_back(uv);
        drag = Drag::Ink;
    } else if (details.page != page) {
        Q_EMIT message(tr("Loading this page…"));
        sync();
    } else if (tool == Tool::Pick) {
        selected = elementAt(page, uv);
        if (selected.valid()) {
            selectedPage = page;
            draft.kind = EditKind::Move;
            draft.target = selected;
            drag = Drag::Object;
            Q_EMIT selectionChanged();
        }
    } else if ((link = linkAt(page, uv)).enabled()) {
        drag = Drag::Link;
    } else if (canCopy) {
        first = last = letter(page, uv, 6);
        if (first >= 0) {
            drag = Drag::Select;
            Q_EMIT selectionChanged();
        }
    } else
        Q_EMIT message(tr("This PDF restricts copying."));
    viewport()->update();
}
void Canvas::mouseMoveEvent(QMouseEvent* event) {
    auto at = local(event->position());
    if (drag == Drag::Pan) {
        scroll(initialScroll.x - at.x + start.x, initialScroll.y - at.y + start.y);
        return;
    }
    if (drag != Drag::None) {
        auto uv = clipped(pages.frame(draft.page).unscaled(at, pages.opts.rotation));
        if (drag == Drag::Select) {
            int n = letter(draft.page, uv, 1e9);
            if (n >= 0)
                last = n;
        } else if (drag == Drag::Ink && draft.stroke.size() < maxStroke &&
                   (uv.x != draft.to.x || uv.y != draft.to.y))
            draft.stroke.push_back(uv);
        draft.to = uv;
        viewport()->update();
        return;
    }
    auto cursor = Qt::ArrowCursor;
    int i = pages.hit(at);
    QString hint;
    if (tool == Tool::Hand)
        cursor = Qt::OpenHandCursor;
    else if (i >= 0) {
        auto uv = pages.frame(i).unscaled(at, pages.opts.rotation);
        if (details.page != i && requested != i && (tool == Tool::Pick || tool == Tool::Select)) {
            requested = i;
            Q_EMIT changed();
        }
        if (tool == Tool::Pick) {
            if (elementAt(i, uv).valid())
                cursor = Qt::SizeAllCursor;
        } else if (tool != Tool::Select)
            cursor = tool == Tool::Add ? Qt::IBeamCursor : Qt::CrossCursor;
        else if (auto dest = linkAt(i, uv); dest.enabled()) {
            cursor = Qt::PointingHandCursor;
            hint =
                dest.url.empty() ? tr("Go to page %1").arg(dest.page + 1) : QString::fromStdWString(dest.url);
        } else if (letter(i, uv, 2) >= 0)
            cursor = Qt::IBeamCursor;
    }
    viewport()->setCursor(cursor);
    viewport()->setToolTip(hint.toHtmlEscaped());
}
void Canvas::mouseReleaseEvent(QMouseEvent* event) {
    if (drag == Drag::None)
        return;
    if (drag == Drag::Pan) {
        cancelGesture();
        viewport()->setCursor(tool == Tool::Hand ? Qt::OpenHandCursor : Qt::ArrowCursor);
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    mouseMoveEvent(event);
    auto at = local(event->position());
    auto distance = std::hypot(at.x - start.x, at.y - start.y);
    auto target = link;
    auto action = drag;
    auto edit = std::move(draft);
    cancelGesture();
    if (action == Drag::Link && distance < 5 * scale)
        Q_EMIT follow(target);
    else if (((action == Drag::Highlight || action == Drag::Object) && distance >= 3 * scale) ||
             (action == Drag::Ink && edit.stroke.size() > 1))
        Q_EMIT revise(std::move(edit));
    else if (action == Drag::Select)
        Q_EMIT selectionChanged();
}
void Canvas::mouseDoubleClickEvent(QMouseEvent* event) {
    auto at = local(event->position());
    int i = pages.hit(at);
    if (event->button() != Qt::LeftButton || i < 0 || details.page != i)
        return;
    auto uv = pages.frame(i).unscaled(at, pages.opts.rotation);
    if (tool == Tool::Pick) {
        auto element = elementAt(i, uv);
        if (element.valid() && !element.image)
            Q_EMIT typeText(i, {}, element);
    } else if (tool == Tool::Select && details.text) {
        auto& text = details.text->value;
        first = last = letter(i, uv, 4);
        if (first < 0)
            return;
        while (first && !std::iswspace(text[first - 1]))
            --first;
        while (last + 1 < int(text.size()) && !std::iswspace(text[last + 1]))
            ++last;
        Q_EMIT selectionChanged();
        viewport()->update();
    }
}
} // namespace viewer
