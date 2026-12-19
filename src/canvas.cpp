#include "ui.h"
#include <windowsx.h>
#include <array>

namespace pdf {
namespace {
RECT asRect(double x, double y, double w, double h) {
    return {LONG(std::lround(x)), LONG(std::lround(y)), LONG(std::lround(x + w)), LONG(std::lround(y + h))};
}
void drawImage(HDC dc, const Raster& raster, RECT rect, bool preview = false) {
    auto bmi = bitmapInfo(raster);
    auto c = raster.tile.clip;
    int w = rect.right - rect.left, h = rect.bottom - rect.top;
    if (w <= 0 || h <= 0)
        return;
    if (preview) {
        SetStretchBltMode(dc, HALFTONE);
        SetBrushOrgEx(dc, 0, 0, nullptr);
    }
    StretchDIBits(dc, rect.left, rect.top, w, h, 0, 0, c.w, c.h, raster.pixels.get(), &bmi, DIB_RGB_COLORS,
                  SRCCOPY);
}
constexpr int scrollRange = 100000000;
void setBar(HWND h, int bar, double position, double max, int span) {
    SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS};
    if (max > 0) {
        double scale = std::min(1., scrollRange / (max + span));
        info.nMax = int(std::round((max + span) * scale)) - 1;
        info.nPage = std::max(1, int(std::round(span * scale)));
        info.nPos = int(std::round(position * scale));
    }
    SetScrollInfo(h, bar, &info, TRUE);
}
} // namespace
void Window::scrollbars() {
    setBar(canvas, SB_HORZ, layout.x, layout.maxX(), layout.width);
    setBar(canvas, SB_VERT, layout.y, layout.maxY(), layout.height);
}
void Window::resizeCanvas() {
    if (!loaded() || !layout.count())
        return;
    RECT rect{};
    GetWindowRect(canvas, &rect);
    int w = std::max(1L, rect.right - rect.left), h = std::max(1L, rect.bottom - rect.top);
    auto pos = layout.anchor(center());
    int originalW = layout.width, originalH = layout.height, originalDpi = layout.opts.dpi;
    layout.opts.dpi = dpi;
    layout.width = w;
    layout.height = h;
    bool v = false, hz = false;
    for (int pass = 0; pass < 3; ++pass) {
        layout.reflow();
        bool wantV = layout.maxY() > 0, wantH = layout.maxX() > 0;
        if (v == wantV && hz == wantH)
            break;
        v = wantV;
        hz = wantH;
        layout.width = std::max(1, w - (v ? GetSystemMetricsForDpi(SM_CXVSCROLL, dpi) : 0));
        layout.height = std::max(1, h - (hz ? GetSystemMetricsForDpi(SM_CYHSCROLL, dpi) : 0));
    }
    layout.reflow();
    layout.restore(pos, center());
    scrollbars();
    if (originalW != layout.width || originalH != layout.height || originalDpi != dpi)
        changed(true);
}
void Window::changed(bool interactive) {
    if (!loaded())
        return;
    ++gen.view;
    editor.hover = {};
    if (editor.selected.valid()) {
        auto [first, last] = layout.visible();
        if (editor.selectedPage < first || editor.selectedPage > last)
            editor.selected = {};
    }
    prefetched = false;
    hoverText.clear();
    hoverPage = waitingClick = -1;
    pending.discard(
        [](auto& j) { return j.renderJob() || j.kind == Kind::Links || j.kind == Kind::Measure; });
    if (engine.active() &&
        (running == Kind::Prefetch || running == Kind::Thumbnail || running == Kind::Screen))
        engine.cancel();
    if (interactive) {
        moving = true;
        SetTimer(hwnd, settleTimer, 135, nullptr);
    }
    ensureCurrentThumb();
    scrollbars();
    redraw();
    syncControls();
    PostMessageW(hwnd, requestWork, 0, 0);
}
void Window::changeView(ViewOptions options, Point pivot) {
    if (!ready())
        return;
    auto position = layout.anchor(pivot);
    bool rotation = options.rotation != layout.opts.rotation;
    layout.opts = options;
    layout.page = position.page;
    layout.reflow();
    resizeCanvas();
    layout.restore(position, pivot);
    if (rotation) {
        thumbs.clear();
        badThumbs.clear();
        InvalidateRect(item(UI_LIST), nullptr, FALSE);
    }
    badPages.clear();
    edge = tileSize;
    status(L"");
    changed(true);
}
void Window::zoom(int steps, Point pivot) {
    if (!ready() || !steps)
        return;
    auto opts = layout.opts;
    int page = layout.atY(pivot.y);
    double value = layout.frame(page).zoom;
    constexpr std::array<double, 16> stops{.25,  .333333, .5,   .667, .75, .9, 1, 1.1,
                                           1.25, 1.5,     1.75, 2,    3,   4,  6, 8};
    for (int i = 0; i < std::min(16, std::abs(steps)); ++i) {
        if (steps > 0) {
            auto next = std::upper_bound(stops.begin(), stops.end(), value + .00001);
            value = next == stops.end() ? 8. : *next;
        } else {
            auto prev = std::lower_bound(stops.begin(), stops.end(), value - .00001);
            value = prev == stops.begin() ? .25 : *std::prev(prev);
        }
    }
    opts.fit = Fit::Manual;
    opts.zoom = value;
    changeView(opts, pivot);
}
void Window::scroll(double x, double y) {
    auto before = Point{layout.x, layout.y};
    layout.scroll(x, y);
    if (layout.x == before.x && layout.y == before.y)
        return;
    message.clear();
    changed(true);
}
void Window::scrollCommand(int bar, int op) {
    if (!ready())
        return;
    bool v = bar == SB_VERT;
    double pos = v ? layout.y : layout.x, max = v ? layout.maxY() : layout.maxX();
    int length = v ? layout.height : layout.width;
    switch (op) {
    case SB_TOP:
        pos = 0;
        break;
    case SB_BOTTOM:
        pos = max;
        break;
    case SB_PAGEUP:
        pos -= length;
        break;
    case SB_PAGEDOWN:
        pos += length;
        break;
    case SB_LINEUP:
        pos -= unit(36);
        break;
    case SB_LINEDOWN:
        pos += unit(36);
        break;
    case SB_THUMBPOSITION:
    case SB_THUMBTRACK: {
        SCROLLINFO info{sizeof(info), SIF_TRACKPOS | SIF_RANGE | SIF_PAGE};
        GetScrollInfo(canvas, bar, &info);
        int limit = std::max(1, int(info.nMax + 1 - info.nPage));
        pos = max * info.nTrackPos / limit;
        break;
    }
    default:
        return;
    }
    scroll(v ? layout.x : pos, v ? pos : layout.y);
}
void Window::wheel(WPARAM keys, LPARAM point, bool horizontal) {
    if (!ready())
        return;
    int delta = GET_WHEEL_DELTA_WPARAM(keys);
    if (LOWORD(keys) & MK_CONTROL) {
        wheelZoom += delta;
        int steps = wheelZoom / WHEEL_DELTA;
        wheelZoom %= WHEEL_DELTA;
        POINT at{GET_X_LPARAM(point), GET_Y_LPARAM(point)};
        ScreenToClient(canvas, &at);
        Point p{double(at.x), double(at.y)};
        zoom(steps, layout.hit(p) >= 0 ? p : center());
        return;
    }
    UINT lines = 3;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    if (!lines)
        return;
    double step = lines == WHEEL_PAGESCROLL ? layout.height : unit(29) * double(std::min(lines, 40u));
    bool across = horizontal || (LOWORD(keys) & MK_SHIFT);
    double amount = step * delta / WHEEL_DELTA;
    if (across) {
        scroll(layout.x + (horizontal ? amount : -amount), layout.y);
        return;
    }
    if (!layout.opts.continuous &&
        ((delta > 0 && layout.y == 0) || (delta < 0 && layout.y == layout.maxY()))) {
        wheelDelta += delta;
        if (std::abs(wheelDelta) >= WHEEL_DELTA) {
            navigate(layout.page + (delta > 0 ? -1 : 1), false);
            wheelDelta = 0;
        }
        return;
    }
    wheelDelta = 0;
    scroll(layout.x, layout.y - amount);
}

void Window::paintCanvas(HDC dc, RECT dirty) {
    fill(dc, dirty, colors.canvas);
    if (!loaded())
        return;
    auto [first, last] = layout.visible();
    for (int i = first; i <= last; ++i)
        paintPage(dc, i, dirty);
    if (GetFocus() == canvas && !(SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        RECT focus{1, 1, layout.width - 1, layout.height - 1};
        DrawFocusRect(dc, &focus);
    }
}
void Window::paintPage(HDC dc, int i, RECT dirty) {
    auto f = layout.frame(i);
    RECT page = asRect(f.left, f.top, f.width, f.height), visible{};
    RECT edgeRect = page;
    InflateRect(&edgeRect, 1, 1);
    if (!IntersectRect(&visible, &edgeRect, &dirty))
        return;
    outline(dc, edgeRect, colors.pageEdge);
    int saved = SaveDC(dc);
    IntersectClipRect(dc, page.left, page.top, page.right, page.bottom);
    fill(dc, page, colors.paper);
    if (layout.geometry(i).failed || badPages.contains(i)) {
        RECT msg{0, std::max(0L, page.top), layout.width, std::min(LONG(layout.height), page.bottom)};
        drawLabel(dc, fonts.strong, RGB(135, 40, 26), msg,
                  L"Could not display page " + std::to_wstring(i + 1) + L".");
        RestoreDC(dc, saved);
        return;
    }
    if (layout.geometry(i).known) {
        auto keys = layout.tiles(gen.document, i, edge);
        bool missing = false;
        for (auto& key : keys)
            if (!pages.get(key)) {
                missing = true;
                break;
            }
        // Scale a previous surface only while waiting for exact pixel tiles.
        if (missing) {
            int previewWidth = 0, previewHeight = 0;
            for (auto it = pages.entries().begin(); it != pages.entries().end(); ++it) {
                auto& t = (*it)->tile;
                if (t.doc != gen.document || t.page != i || t.rotation != layout.opts.rotation ||
                    (t.width == f.width && t.height == f.height && t.clip.w <= edge && t.clip.h <= edge))
                    continue;
                if (!previewWidth) {
                    previewWidth = t.width;
                    previewHeight = t.height;
                }
                if (previewWidth != t.width || previewHeight != t.height)
                    continue;
                double sx = double(f.width) / t.width, sy = double(f.height) / t.height;
                auto r = asRect(f.left + t.clip.x * sx, f.top + t.clip.y * sy, t.clip.w * sx, t.clip.h * sy);
                if (IntersectRect(&visible, &dirty, &r) && r.right - r.left < 32768 &&
                    r.bottom - r.top < 32768)
                    drawImage(dc, **it, r, true);
            }
        }
        for (auto& t : keys) {
            RECT r = asRect(f.left + t.clip.x, f.top + t.clip.y, t.clip.w, t.clip.h);
            if (!IntersectRect(&visible, &r, &dirty))
                continue;
            if (auto bitmap = pages.get(t))
                drawImage(dc, *bitmap, r);
        }
        paintMarks(dc, i);
    }
    RestoreDC(dc, saved);
}
void Window::paintMarks(HDC dc, int index) {
    auto f = layout.frame(index);
    auto mark = [&](const std::vector<Box>& boxes, int first, int end, COLORREF tint) {
        auto brush = CreateSolidBrush(tint);
        auto old = SelectObject(dc, brush);
        for (int n = first; n < end; ++n) {
            auto box = rotate(boxes[n], layout.opts.rotation);
            if (box.left >= box.right || box.top >= box.bottom)
                continue;
            auto r = asRect(f.left + box.left * f.width, f.top + box.top * f.height,
                            (box.right - box.left) * f.width, (box.bottom - box.top) * f.height);
            if (r.right < 0 || r.bottom < 0 || r.left >= layout.width || r.top >= layout.height)
                continue;
            PatBlt(dc, r.left, r.top, std::max(1L, r.right - r.left), std::max(1L, r.bottom - r.top),
                   0x00A000C9); // D AND P
        }
        SelectObject(dc, old);
        DeleteObject(brush);
    };
    if (find.match && find.match->page == index)
        mark(find.match->boxes, 0, int(find.match->boxes.size()), RGB(255, 213, 68));
    if (selection.valid() && selection.page == index)
        mark(selection.data->boxes, selection.first, selection.after, RGB(150, 207, 255));
    if (editor.active)
        paintEditor(dc, index);
}

void Window::ensureCurrentThumb() {
    if (!loaded() || panel != Panel::Pages)
        return;
    HWND list = item(UI_LIST);
    int sel = int(SendMessageW(list, LB_GETCURSEL, 0, 0));
    if (sel == layout.page)
        return;
    // Selecting the first partly clipped row can synchronously scroll the
    // native list. Move the viewport and select in one redraw instead.
    RECT client{};
    GetClientRect(list, &client);
    int height = int(SendMessageW(list, LB_GETITEMHEIGHT, 0, 0));
    int topIndex = int(SendMessageW(list, LB_GETTOPINDEX, 0, 0));
    int rows = height > 0 ? std::max(1, int(client.bottom) / height) : 1;
    int target = std::clamp(topIndex, std::max(0, layout.page - rows + 1), layout.page);
    bool reposition = target != topIndex && (GetWindowLongPtrW(list, GWL_STYLE) & WS_VISIBLE);
    if (reposition) {
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LB_SETTOPINDEX, target, 0);
    }
    SendMessageW(list, LB_SETCURSEL, layout.page, 0);
    if (reposition) {
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        RedrawWindow(list, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ERASE);
    }
}
void Window::drawThumb(const DRAWITEMSTRUCT& d) {
    int i = int(d.itemID);
    if (!loaded() || i < 0 || i >= doc.pages)
        return;
    auto dc = d.hDC;
    RECT r = d.rcItem;
    bool active = layout.page == i;
    fill(dc, r, colors.surface);
    RECT inner = r;
    InflateRect(&inner, -unit(8), -unit(3));
    if (active)
        rounded(dc, inner, unit(10), colors.active);
    if (d.itemState & ODS_FOCUS)
        DrawFocusRect(dc, &inner);
    int yLow = r.bottom - unit(30);
    int w = std::max(1, std::min(unit(125), int(r.right - r.left) - unit(35)));
    int h = std::max(1, yLow - int(r.top) - unit(13));
    auto t = previewTile(gen.document, i, layout.geometry(i).points, layout.opts.rotation, w, h,
                         Purpose::Thumbnail);
    auto dest =
        asRect((r.left + r.right - t.width) / 2, (r.top + unit(12) + yLow - t.height) / 2, t.width, t.height);
    fill(dc, dest, colors.paper);
    auto border = dest;
    InflateRect(&border, 1, 1);
    outline(dc, border, active ? colors.accent : colors.line);
    if (auto ptr = thumbs.get(t))
        drawImage(dc, *ptr, dest);
    else if (badThumbs.contains(i))
        drawLabel(dc, fonts.normal, RGB(128, 70, 50), dest, L"—");
    RECT label{r.left, yLow, r.right, r.bottom - unit(3)};
    drawLabel(dc, active ? fonts.strong : fonts.normal,
              active ? (colors.contrast ? colors.onAccent : colors.accent) : colors.text, label,
              std::to_wstring(i + 1));
    if (acc && namedThumbs.insert(i).second) {
        name(d.hwndItem, L"Page " + std::to_wstring(i + 1), i + 1);
        // Accessibility properties follow the virtual rows as they scroll.
        if (namedThumbs.size() > 64) {
            int first = int(SendMessageW(d.hwndItem, LB_GETTOPINDEX, 0, 0));
            std::erase_if(namedThumbs, [&](int row) {
                if (row >= first - 1 && row <= first + 48)
                    return false;
                acc->ClearHwndProps(d.hwndItem, OBJID_CLIENT, row + 1, &PROPID_ACC_NAME, 1);
                return true;
            });
        }
    }
}

const Link* Window::linkAt(int page, Point at) const {
    auto row = links.find(page);
    if (row == links.end())
        return nullptr;
    auto p = layout.frame(page).unscaled(at, layout.opts.rotation);
    for (auto it = row->second.rbegin(); it != row->second.rend(); ++it) {
        auto b = it->area;
        if (p.x >= b.left && p.x <= b.right && p.y >= b.top && p.y <= b.bottom)
            return &*it;
    }
    return nullptr;
}
void Window::updateHover(Point at) {
    if (ready() && editor.active) {
        editHover(at);
        return;
    }
    hoverPage = ready() ? layout.hit(at) : -1;
    std::wstring text;
    auto cursor = hand ? IDC_HAND : IDC_ARROW;
    if (hoverPage >= 0) {
        if (!links.contains(hoverPage) && !pending.has(Kind::Links) &&
            (!engine.active() || running != Kind::Links)) {
            Job j{Kind::Links};
            j.page = hoverPage;
            enqueue(std::move(j));
        }
        if (auto link = linkAt(hoverPage, at)) {
            if (!link->target.enabled()) {
                text = L"This link type is disabled.";
                cursor = IDC_NO;
            } else {
                cursor = IDC_HAND;
                text = !link->target.url.empty() ? link->target.url
                                                 : L"Go to page " + std::to_wstring(link->target.page + 1);
            }
        } else if (!hand && doc.canCopy)
            cursor = IDC_IBEAM;
    }
    SetCursor(LoadCursorW(nullptr, cursor));
    if (hoverText != text) {
        SendMessageW(tips, TTM_POP, 0, 0);
        hoverText = std::move(text);
        updateStatus();
    }
}
void Window::clearSelection() {
    ++textId;
    pending.discard([](const Job& j) { return j.kind == Kind::Text; });
    if (engine.active() && running == Kind::Text)
        engine.cancel();
    bool visible = selection.valid();
    selection = {};
    if (visible)
        redraw();
}
void Window::adjustSelection() {
    if (!selection.data || !selection.moved || selection.page < 0)
        return;
    auto f = layout.frame(selection.page);
    int w = f.width, h = f.height;
    if (layout.opts.rotation & 1)
        std::swap(w, h);
    if (selection.anchor < 0)
        selection.anchor =
            selection.data->nearest(f.unscaled(selection.origin, layout.opts.rotation), w, h, unit(16));
    if (selection.anchor < 0)
        return;
    int i = selection.data->nearest(f.unscaled(selection.cursor, layout.opts.rotation), w, h, 1.e12);
    if (i < 0)
        return;
    auto& value = selection.data->value;
    selection.first = std::min(selection.anchor, i);
    selection.after = std::max(selection.anchor, i) + 1;
    if (selection.first && IS_LOW_SURROGATE(value[selection.first]))
        --selection.first;
    if (selection.after < int(value.size()) && IS_HIGH_SURROGATE(value[selection.after - 1]))
        ++selection.after;
    redraw();
}
void Window::mouseDown(Point p, bool middle) {
    if (!ready())
        return;
    SetFocus(canvas);
    clearSelection();
    message.clear();
    if (editor.active && !middle) {
        editDown(p, false);
        return;
    }
    updateHover(p);
    int index = layout.hit(p);
    lastMouse = p;
    if (middle || hand) {
        panning = true;
        clickAt = p;
        waitingClick = middle ? -1 : index;
        SetCapture(canvas);
        SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
        return;
    }
    if (index < 0)
        return;
    selection.page = index;
    selection.origin = selection.cursor = p;
    selection.dragging = true;
    SetCapture(canvas);
}
void Window::mouseMove(Point p) {
    if (!ready())
        return;
    if (editor.gesture && !editor.released) {
        editMove(p);
        return;
    }
    if (panning) {
        if (std::abs(p.x - clickAt.x) + std::abs(p.y - clickAt.y) > unit(3))
            waitingClick = -1;
        scroll(layout.x + lastMouse.x - p.x, layout.y + lastMouse.y - p.y);
        lastMouse = p;
        return;
    }
    if (selection.dragging) {
        selection.cursor = p;
        if (!selection.moved &&
            (std::abs(p.x - selection.origin.x) + std::abs(p.y - selection.origin.y) > unit(3))) {
            selection.moved = true;
            if (doc.canCopy)
                requestText(TextUse::Drag, selection.page);
            else
                status(L"Copying is restricted by this PDF.");
        }
        adjustSelection();
        return;
    }
    TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, canvas};
    TrackMouseEvent(&track);
    lastMouse = p;
    updateHover(p);
}
void Window::mouseUp(Point p) {
    if (editor.gesture && !editor.released) {
        editUp(p);
        return;
    }
    if (!ready() || (!panning && !selection.dragging))
        return;
    bool click = panning ? waitingClick >= 0 : !selection.moved;
    int i = panning ? waitingClick : selection.page;
    waitingClick = -1;
    if (selection.dragging) {
        selection.cursor = p;
        adjustSelection();
    }
    panning = selection.dragging = false;
    if (GetCapture() == canvas)
        ReleaseCapture();
    if (!click || i < 0 || i != layout.hit(p))
        return;
    if (!links.contains(i)) {
        waitingClick = i;
        clickAt = p;
        Job j{Kind::Links};
        j.page = i;
        enqueue(std::move(j));
    } else if (auto link = linkAt(i, p))
        goDestination(link->target);
}
LRESULT CALLBACK Window::documentProc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
    try {
        return reinterpret_cast<Window*>(data)->documentMessage(h, msg, w, l);
    } catch (const Problem& e) {
        alert(GetParent(h), e.message);
    } catch (...) {
        reinterpret_cast<Window*>(data)->status(L"Insufficient resources to display this region.");
    }
    return 0;
}
LRESULT Window::documentMessage(HWND h, UINT msg, WPARAM w, LPARAM l) {
    auto p = Point{double(GET_X_LPARAM(l)), double(GET_Y_LPARAM(l))};
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(h, &ps);
        struct End {
            HWND h;
            PAINTSTRUCT& ps;
            ~End() { EndPaint(h, &ps); }
        } end{h, ps};
        paintCanvas(dc, ps.rcPaint);
        return 0;
    }
    case WM_PRINTCLIENT: {
        RECT r{};
        GetClientRect(h, &r);
        paintCanvas(HDC(w), r);
        return 0;
    }
    case WM_MOUSEHWHEEL:
    case WM_MOUSEWHEEL: {
        HWND under = WindowFromPoint({GET_X_LPARAM(l), GET_Y_LPARAM(l)});
        if (panel != Panel::Hidden && (under == item(UI_LIST) || under == item(UI_TREE)) &&
            !(LOWORD(w) & MK_CONTROL))
            SendMessageW(under, msg, w, l);
        else
            wheel(w, l, msg == WM_MOUSEHWHEEL);
        return 0;
    }
    case WM_VSCROLL:
    case WM_HSCROLL:
        scrollCommand(msg == WM_VSCROLL ? SB_VERT : SB_HORZ, LOWORD(w));
        return 0;
    case WM_LBUTTONDOWN:
    case WM_MBUTTONDOWN:
        mouseDown(p, msg == WM_MBUTTONDOWN);
        return 0;
    case WM_LBUTTONDBLCLK:
        if (ready() && editor.active)
            editDown(p, true);
        else
            mouseDown(p, false);
        return 0;
    case WM_MOUSEMOVE:
        mouseMove(p);
        return 0;
    case WM_LBUTTONUP:
    case WM_MBUTTONUP:
        mouseUp(p);
        return 0;
    case WM_CAPTURECHANGED:
        panning = selection.dragging = false;
        if (editor.gesture && !editor.released)
            cancelGesture();
        return 0;
    case WM_MOUSELEAVE:
        hoverPage = -1;
        if (editor.hover.valid()) {
            editor.hover = {};
            redraw();
        }
        hoverText.clear();
        updateStatus();
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT && ready()) {
            if (panning)
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            else if (selection.dragging)
                SetCursor(LoadCursorW(nullptr, IDC_IBEAM));
            else {
                POINT at{};
                GetCursorPos(&at);
                ScreenToClient(h, &at);
                updateHover({double(at.x), double(at.y)});
            }
            return TRUE;
        }
        break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_UPDATEUISTATE:
        redraw();
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, documentProc, 1);
        break;
    }
    return DefSubclassProc(h, msg, w, l);
}
} // namespace pdf
