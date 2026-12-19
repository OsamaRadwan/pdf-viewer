#include "ui.h"

namespace pdf {
namespace {
Point clipped(Point p) {
    return {std::clamp(p.x, 0., 1.), std::clamp(p.y, 0., 1.)};
}
RECT rectangle(Point a, Point b) {
    return {LONG(std::floor(std::min(a.x, b.x))), LONG(std::floor(std::min(a.y, b.y))),
            LONG(std::ceil(std::max(a.x, b.x))), LONG(std::ceil(std::max(a.y, b.y)))};
}
} // namespace
void Window::requestElements(int page) {
    if (!ready() || editor.busy() || !editor.active || editor.tool != C_PICK || page < 0 ||
        page >= doc.pages || page == editor.objectsPage || page == editor.requestedPage)
        return;
    editor.requestedPage = page;
    Job job{Kind::Elements};
    job.page = page;
    job.ticket = editor.request = ++nextId;
    enqueue(std::move(job));
}
void Window::cycleObject(int direction) {
    cancelGesture();
    int page = layout.page;
    if (editor.objectsPage != page) {
        editor.selectStep = direction;
        requestElements(page);
        return;
    }
    auto& objects = editor.objects;
    if (objects.empty()) {
        status(L"No editable text or images on this page.");
        return;
    }
    int n = int(objects.size());
    int index = direction > 0 ? 0 : n - 1;
    if (editor.selected.valid() && editor.selectedPage == page) {
        auto it = std::find_if(objects.begin(), objects.end(),
                               [&](auto& obj) { return obj.index == editor.selected.index; });
        if (it != objects.end())
            index = (int(it - objects.begin()) + n + direction) % n;
    }
    editor.selectedPage = page;
    editor.selected = objects[index];
    auto bounds = editor.selected.bounds;
    Point uv = clipped({(bounds.left + bounds.right) * .5, (bounds.top + bounds.bottom) * .5});
    auto pt = layout.frame(page).device(uv, layout.opts.rotation);
    if (pt.x < 0 || pt.x >= layout.width || pt.y < 0 || pt.y >= layout.height) {
        layout.restore({page, uv}, center());
        changed();
    }
    status(std::wstring(editor.selected.image ? L"Image " : L"Text ") + std::to_wstring(index + 1) + L" of " +
           std::to_wstring(n) + L". " + editHint());
    syncControls();
    redraw();
}
void Window::nudgeObject(int key, bool large) {
    auto p = editor.selectedPage;
    auto size = layout.geometry(p).points.turned(layout.opts.rotation);
    double step = large ? 10. : 1.;
    double dx = key == VK_RIGHT ? step : key == VK_LEFT ? -step : 0.;
    double dy = key == VK_DOWN ? step : key == VK_UP ? -step : 0.;
    auto dest = rotate(Point{.5 + dx / size.w, .5 + dy / size.h}, -layout.opts.rotation);
    revise({EditKind::Move, p, editor.selected, {.5, .5}, clipped(dest)});
}
Element Window::elementAt(int page, Point uv) const {
    if (page != editor.objectsPage || page < 0)
        return {};
    auto f = layout.frame(page);
    int w = f.width, h = f.height;
    if (layout.opts.rotation & 1)
        std::swap(w, h);
    // Text can be overlaid on a scanned image. Prefer a nearby text run
    // to the background image while respecting paint order for overlaps.
    double best = unit(4) * unit(4) + .01;
    Element result;
    for (auto it = editor.objects.rbegin(); it != editor.objects.rend(); ++it) {
        auto box = it->bounds;
        double dx = (uv.x - std::clamp(uv.x, double(box.left), double(box.right))) * w;
        double dy = (uv.y - std::clamp(uv.y, double(box.top), double(box.bottom))) * h;
        double d = dx * dx + dy * dy;
        if (it->image) {
            if (!result.valid() && d == 0)
                result = *it;
        } else if (d < best) {
            result = *it;
            best = d;
            if (d == 0)
                break;
        }
    }
    return result;
}
void Window::editHover(Point at) {
    auto cursor = IDC_ARROW;
    int page = layout.hit(at);
    Element hover;
    if (editor.busy() && !editor.drawing())
        cursor = IDC_APPSTARTING;
    else if (page >= 0 && !io.active()) {
        if (editor.tool == C_PICK) {
            if (!editor.gesture)
                requestElements(page);
            hover = elementAt(page, layout.frame(page).unscaled(at, layout.opts.rotation));
            if (hover.valid())
                cursor = hover.image || (editor.selected.index == hover.index && editor.selectedPage == page)
                             ? IDC_SIZEALL
                             : IDC_IBEAM;
        } else
            cursor = editor.tool == C_ADD_TEXT ? IDC_IBEAM : IDC_CROSS;
    }
    if (editor.gesture && !editor.released && editor.tool == C_PICK)
        cursor = IDC_SIZEALL;
    SetCursor(LoadCursorW(nullptr, cursor));
    if (hoverPage != page || hover.index != editor.hover.index) {
        hoverPage = page;
        editor.hover = hover;
        redraw();
    }
}
void Window::cancelGesture() {
    editor.selectStep = 0;
    bool capture = editor.gesture && GetCapture() == canvas;
    editor.gesture.reset();
    editor.released = editor.waitingPick = editor.doubleClick = false;
    if (capture)
        ReleaseCapture();
    redraw();
}
void Window::editDown(Point at, bool doubleClick) {
    if (!ready() || (editor.busy() && !editor.drawing()) || taskCancel || io.active() || !doc.canEdit)
        return;
    int page = layout.hit(at);
    cancelGesture();
    SetFocus(canvas);
    if (page < 0) {
        editor.selected = {};
        syncControls();
        return;
    }
    if (!layout.geometry(page).known || layout.geometry(page).failed) {
        status(L"Wait for the page to finish loading.");
        return;
    }
    auto uv = clipped(layout.frame(page).unscaled(at, layout.opts.rotation));
    editor.gesture.emplace();
    auto& edit = *editor.gesture;
    edit.page = page;
    edit.from = edit.to = uv;
    edit.viewRotation = layout.opts.rotation;
    editor.doubleClick = doubleClick;
    editor.hover = {};
    lastMouse = at;
    SetCapture(canvas);
    if (editor.tool == C_PICK) {
        edit.kind = EditKind::Move;
        if (editor.objectsPage == page)
            beginPick();
        else {
            editor.waitingPick = true;
            requestElements(page);
        }
    } else if (editor.tool == C_ADD_TEXT) {
        edit.kind = EditKind::Text;
        edit.label = editor.newText;
    } else if (editor.tool == C_HIGHLIGHT) {
        edit.kind = EditKind::Highlight;
        edit.color = editor.marker;
    } else {
        edit.kind = EditKind::Ink;
        edit.stroke.push_back(uv);
        edit.color = editor.ink;
        edit.thickness = editor.width;
    }
    updateStatus();
}
void Window::beginPick() {
    editor.waitingPick = false;
    auto& edit = *editor.gesture;
    edit.target = elementAt(edit.page, edit.from);
    editor.selected = edit.target;
    editor.selectedPage = edit.page;
    message.clear();
    syncControls();
    if (!edit.target.valid()) {
        cancelGesture();
        status(editor.objects.empty()
                   ? L"No separate text or images here. Choose Add text to write on this page."
                   : L"Select existing text or an image. Double-click text to edit it.");
    } else if (editor.released)
        completeGesture();
    else
        redraw();
}
void Window::editMove(Point at) {
    auto& edit = *editor.gesture;
    auto f = layout.frame(edit.page);
    edit.to = clipped(f.unscaled(at, edit.viewRotation));
    if (edit.kind == EditKind::Ink) {
        auto last = f.device(edit.stroke.back(), edit.viewRotation);
        if (std::hypot(at.x - last.x, at.y - last.y) < std::max(1, unit(1)))
            return;
        if (edit.stroke.size() == maxStroke) {
            // Keep the full gesture, reducing the sampling density on very long paths.
            for (size_t i = 1; i < maxStroke / 2; ++i)
                edit.stroke[i] = edit.stroke[i * 2];
            edit.stroke.resize(maxStroke / 2);
        }
        edit.stroke.push_back(edit.to);
    }
    redraw();
}
void Window::editUp(Point at) {
    editMove(at);
    editor.released = true;
    if (GetCapture() == canvas)
        ReleaseCapture();
    if (!editor.waitingPick)
        completeGesture();
}
void Window::completeGesture() {
    Edit edit = std::move(*editor.gesture);
    bool twice = editor.doubleClick;
    cancelGesture();
    auto f = layout.frame(edit.page);
    auto a = f.device(edit.from, edit.viewRotation), b = f.device(edit.to, edit.viewRotation);
    if (edit.kind == EditKind::Move && std::hypot(a.x - b.x, a.y - b.y) <= unit(3)) {
        if (twice && !edit.target.image)
            editCommand(C_REWRITE);
        return;
    }
    if (edit.kind == EditKind::Text) {
        edit.from = edit.to;
        if (!editTextDialog(hwnd, edit.label))
            return;
        editor.newText = edit.label;
        editor.newText.text.clear();
    } else if (edit.kind == EditKind::Ink && edit.stroke.size() < 2) {
        // A tap is a dot. The PDF path uses round end caps.
        Point end = edit.from;
        end.x += end.x < .5 ? .00001 : -.00001;
        edit.stroke.push_back(end);
    } else if (edit.kind == EditKind::Highlight) {
        if (std::abs(a.x - b.x) < unit(2) || std::abs(a.y - b.y) < unit(2)) {
            status(L"Drag over an area to highlight it.");
            return;
        }
    }
    revise(std::move(edit));
}
void Window::paintEditor(HDC dc, int page) {
    auto f = layout.frame(page);
    int rotation = layout.opts.rotation;
    auto device = [&](Point uv) { return f.device(uv, rotation); };
    auto box = [&](const Element& e, double dx, double dy, bool selected) {
        auto r = e.bounds;
        auto rect = rectangle(device(clipped({r.left + dx, r.top + dy})),
                              device(clipped({r.right + dx, r.bottom + dy})));
        if (rect.left >= rect.right || rect.top >= rect.bottom)
            return;
        int pad = unit(2);
        InflateRect(&rect, pad, pad);
        auto paper = rectangle(device({0., 0.}), device({1., 1.}));
        IntersectRect(&rect, &rect, &paper);
        auto shade = colors.contrast ? colors.accent : RGB(0, 100, 205);
        outline(dc, rect, shade);
        if (selected) {
            InflateRect(&rect, -1, -1);
            outline(dc, rect, shade);
            for (auto x : {rect.left, rect.right})
                for (auto y : {rect.top, rect.bottom}) {
                    RECT dot{x - pad, y - pad, x + pad + 1, y + pad + 1};
                    fill(dc, dot, shade);
                }
        }
    };
    auto gesture = editor.gesture && editor.gesture->page == page ? &*editor.gesture : nullptr;
    if (editor.selected.valid() && editor.selectedPage == page)
        box(editor.selected, 0, 0, true);
    if (!gesture && editor.pendingMarks.empty()) {
        if (editor.hover.valid() && page == hoverPage &&
            (page != editor.selectedPage || editor.hover.index != editor.selected.index))
            box(editor.hover, 0, 0, false);
        return;
    }
    auto draw = [&](const Edit& edit) {
        if (edit.kind == EditKind::Move && edit.target.valid()) {
            box(edit.target, edit.to.x - edit.from.x, edit.to.y - edit.from.y, false);
        } else if (edit.kind == EditKind::Highlight) {
            auto r = rectangle(device(edit.from), device(edit.to));
            auto brush = CreateSolidBrush(RGB(135 + GetRValue(edit.color) * 120 / 255,
                                              135 + GetGValue(edit.color) * 120 / 255,
                                              135 + GetBValue(edit.color) * 120 / 255));
            auto old = SelectObject(dc, brush);
            PatBlt(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, 0x00A000C9);
            SelectObject(dc, old);
            DeleteObject(brush);
        } else if (edit.kind == EditKind::Ink) {
            auto width = f.width / layout.geometry(page).points.turned(rotation).w;
            auto pen =
                CreatePen(PS_SOLID, std::clamp(int(std::round(width * edit.thickness)), 1, 1024), edit.color);
            auto old = SelectObject(dc, pen);
            for (size_t i = 0; i < edit.stroke.size(); ++i) {
                auto pt = device(edit.stroke[i]);
                if (!i)
                    MoveToEx(dc, int(pt.x), int(pt.y), nullptr);
                else
                    LineTo(dc, int(pt.x), int(pt.y));
            }
            SelectObject(dc, old);
            DeleteObject(pen);
        }
    };
    for (auto& mark : editor.pendingMarks)
        if (mark->page == page)
            draw(*mark);
    if (gesture)
        draw(*gesture);
}
} // namespace pdf
