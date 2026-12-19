#include <initguid.h>
#include "ui.h"
#include <uiautomation.h>
#include <windowsx.h>
#include <array>
#include <cwchar>

namespace pdf {
namespace {
struct Button {
    int id;
    wchar_t glyph;
    const wchar_t* label;
    const wchar_t* tip;
};
constexpr Button buttons[] = {
    {C_SIDEBAR, 0xe99c, L"Toggle sidebar", L"Show or hide the sidebar (F4)"},
    {C_OPEN, 0xe838, L"Open", L"Open PDF (Ctrl+O)"},
    {C_PREV, 0xe76b, L"Previous page", L"Previous page"},
    {C_NEXT, 0xe76c, L"Next page", L"Next page"},
    {C_MINUS, 0xe738, L"Zoom out", L"Zoom out (Ctrl+Minus)"},
    {C_PLUS, 0xe710, L"Zoom in", L"Zoom in (Ctrl+Plus)"},
    {C_FIT, 0xe9a6, L"Fit page", L"Fit page (Ctrl+0)"},
    {C_WIDTH, 0, L"Fit width", L"Fit width (Ctrl+2)"},
    {C_FIND, 0xe721, L"Find", L"Find text (Ctrl+F)"},
    {C_PRINT, 0xe749, L"Print", L"Print (Ctrl+P)"},
    {C_EDIT, 0xe70f, L"Edit", L"Show or hide PDF editing tools (Ctrl+E)"},
    {C_PICK, 0xe7c2, L"Select", L"Double-click text to edit. Drag text or an image to move it."},
    {C_REWRITE, 0xe70f, L"Edit text", L"Change selected text (Enter)"},
    {C_ADD_TEXT, 0xe8d2, L"Add text", L"Click a point on the page to add text"},
    {C_HIGHLIGHT, 0xe7e6, L"Highlight", L"Drag a rectangle to highlight an area"},
    {C_INK, 0xe76d, L"Draw", L"Draw a freehand line"},
    {C_STYLE, 0xe790, L"Style", L"Change pen width and color or the active highlighter color"},
    {C_REMOVE, 0xe738, L"Remove", L"Remove the selected text or image (Delete)"},
    {C_ROTATE_PAGE, 0xe7ad, L"Rotate page", L"Rotate the current page clockwise in the edited PDF"},
    {C_DELETE_PAGE, 0xe74d, L"Delete page", L"Delete the current page from the edited PDF"},
    {C_UNDO, 0xe7a7, L"Undo", L"Undo the last edit (Ctrl+Z)"},
    {C_REDO, 0xe7a6, L"Redo", L"Redo the last edit (Ctrl+Y)"},
    {C_SAVE_EDIT, 0xe792, L"Save as", L"Save an edited copy (Ctrl+S)"},
    {C_PREV_MATCH, 0xe70e, L"Previous match", L"Previous match (Shift+F3)"},
    {C_NEXT_MATCH, 0xe70d, L"Next match", L"Next match (F3)"},
    {C_HIDE_FIND, 0xe711, L"Close find", L"Close find (Esc)"},
    {C_PAGES, 0, L"Pages", L"Show page thumbnails"},
    {C_OUTLINE, 0, L"Bookmarks", L"Show bookmarks"},
    {UI_OPEN, 0xe838, L"Open PDF", L"Open PDF (Ctrl+O)"},
    {C_CANCEL, 0, L"Cancel", L"Cancel the current operation (Esc)"},
};
const Button* describe(int id) {
    for (const auto& b : buttons)
        if (id == b.id)
            return &b;
    return nullptr;
}
HFONT makeFont(const wchar_t* family, int height, int weight) {
    return CreateFontW(-height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, family);
}
} // namespace
void rounded(HDC dc, RECT r, int radius, COLORREF color) {
    auto brush = CreateSolidBrush(color);
    auto previous = SelectObject(dc, brush);
    auto pen = SelectObject(dc, GetStockObject(NULL_PEN));
    RoundRect(dc, r.left, r.top, r.right + 1, r.bottom + 1, radius, radius);
    SelectObject(dc, pen);
    SelectObject(dc, previous);
    DeleteObject(brush);
}
namespace {
void move(HWND h, int x, int y, int w, int height, bool visible = true) {
    SetWindowPos(h, nullptr, x, y, std::max(1, w), std::max(1, height),
                 SWP_NOZORDER | SWP_NOACTIVATE | (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
}
} // namespace
void drawLabel(HDC dc, HFONT font, COLORREF color, RECT rect, std::wstring_view text, UINT flags) {
    auto original = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text.data(), int(text.size()), &rect, flags);
    SelectObject(dc, original);
}
void fill(HDC dc, RECT rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, HBRUSH(GetStockObject(DC_BRUSH)));
}
void outline(HDC dc, RECT rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FrameRect(dc, &rect, HBRUSH(GetStockObject(DC_BRUSH)));
}
void Fonts::clear() {
    for (auto f : {normal, strong, icons, heading})
        if (f)
            DeleteObject(f);
    normal = strong = icons = heading = nullptr;
}
void Fonts::rebuild(int dpi) {
    clear();
    auto size = [&](int dip) { return MulDiv(dip, dpi, 96); };
    normal = makeFont(L"Segoe UI", size(14), FW_NORMAL);
    strong = makeFont(L"Segoe UI", size(14), FW_SEMIBOLD);
    heading = makeFont(L"Segoe UI", size(25), FW_SEMIBOLD);
    icons = makeFont(L"Segoe Fluent Icons", size(17), FW_NORMAL);
}

Window::~Window() {
    if (acc)
        acc->Release();
    if (illustration)
        DestroyIcon(illustration);
    if (full && menu)
        DestroyMenu(menu);
}
void Window::name(HWND child, const std::wstring& value, LONG sub) {
    if (!acc)
        return;
    if (sub == CHILDID_SELF) {
        auto& previous = accessibleNames[GetDlgCtrlID(child)];
        if (previous == value)
            return;
        previous = value;
    }
    acc->SetHwndPropStr(child, OBJID_CLIENT, sub, PROPID_ACC_NAME, value.c_str());
}
void Window::refreshTheme(ThemeMode mode) {
    colors = Theme(mode);
    colors.frame(hwnd);
    // Apply only to children. SetWindowTheme sends WM_THEMECHANGED synchronously.
    for (int id : {UI_CANVAS, UI_LIST, UI_TREE, UI_PAGE, UI_ZOOM, UI_FIND, UI_CASE})
        colors.control(item(id));
    SendMessageW(item(UI_FIND), EM_SETCUEBANNER, TRUE, LPARAM(colors.dark ? L"" : L"Find in document"));
    colors.control(tips);
    menuStyle.update(menu, colors);
    if (!full)
        DrawMenuBar(hwnd);
    RedrawWindow(hwnd, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}
void Window::setDpi(int scale) {
    dpi = scale;
    fonts.rebuild(scale);
    if (illustration)
        DestroyIcon(illustration);
    illustration = HICON(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(APP_ICON), IMAGE_ICON,
                                    unit(82), unit(82), LR_DEFAULTCOLOR));
    for (HWND child = GetWindow(hwnd, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        int id = GetDlgCtrlID(child);
        auto font = (id == UI_HEADING) ? fonts.heading : fonts.normal;
        SendMessageW(child, WM_SETFONT, WPARAM(font), FALSE);
    }
    SendMessageW(item(UI_LIST), LB_SETITEMHEIGHT, 0, std::min(255, unit(166)));
    TreeView_SetItemHeight(item(UI_TREE), unit(25));
    thumbs.clear();
    badThumbs.clear();
    placeControls();
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}
void Window::createControls() {
    settings = prefs.load();
    layout.opts = {settings.fit, settings.zoom, 0, dpi, settings.continuous};
    CoCreateInstance(CLSID_AccPropServices, nullptr, CLSCTX_INPROC_SERVER, IID_IAccPropServices,
                     reinterpret_cast<void**>(&acc));
    menu = GetMenu(hwnd);
    tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                           CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd, nullptr,
                           GetModuleHandleW(nullptr), nullptr);
    SendMessageW(tips, TTM_SETMAXTIPWIDTH, 0, 400);
    auto add = [&](int id, const wchar_t* type, const wchar_t* label, DWORD style, DWORD ext = 0) {
        HWND child = CreateWindowExW(ext, type, label, WS_CHILD | WS_CLIPSIBLINGS | style, 0, 0, 1, 1, hwnd,
                                     HMENU(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
        if (!child)
            systemError(L"Cannot create a viewer control.");
        if (id != UI_CANVAS)
            SetWindowSubclass(child, controlProc, 1, DWORD_PTR(this));
        return child;
    };
    auto tool = [&](int id, const wchar_t* tip) {
        tooltips[id] = tip;
        TOOLINFOW info{sizeof(info)};
        info.hwnd = hwnd;
        info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        info.uId = UINT_PTR(item(id));
        info.lpszText = tooltips[id].data();
        SendMessageW(tips, TTM_ADDTOOLW, 0, LPARAM(&info));
    };
    auto button = [&](int id) {
        auto& b = *describe(id);
        add(id, WC_BUTTONW, b.label, WS_TABSTOP | BS_OWNERDRAW);
        tool(id, b.tip);
    };
    auto edit = [&](int id, const wchar_t* label, int limit, DWORD style) {
        auto field = add(id, WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL | style, WS_EX_CLIENTEDGE);
        name(field, label);
        SendMessageW(field, EM_SETLIMITTEXT, limit, 0);
        tool(id, label);
    };
    auto label = [&](int id, const wchar_t* text, DWORD align = SS_LEFT) {
        add(id, WC_STATICW, text, SS_NOPREFIX | SS_CENTERIMAGE | SS_ENDELLIPSIS | align);
    };
    button(C_SIDEBAR);
    button(C_OPEN);
    button(C_PREV);
    edit(UI_PAGE, L"Go to page (Ctrl+G). Press Enter to jump.", 10, ES_CENTER | ES_NUMBER);
    label(UI_TOTAL, L"");
    button(C_NEXT);
    button(C_MINUS);
    edit(UI_ZOOM, L"Zoom percentage, 25 to 800. Press Enter to apply.", 10, ES_CENTER);
    for (int id : {C_PLUS, C_FIT, C_WIDTH, C_EDIT, C_FIND, C_PRINT})
        button(id);
    for (int id = C_PICK; id <= C_SAVE_EDIT; ++id)
        button(id);
    edit(UI_FIND, L"Find text", 1024, ES_LEFT);
    button(C_PREV_MATCH);
    button(C_NEXT_MATCH);
    add(UI_CASE, WC_BUTTONW, L"Match case", WS_TABSTOP | BS_AUTOCHECKBOX);
    label(UI_FIND_STATE, L"");
    button(C_HIDE_FIND);
    button(C_PAGES);
    button(C_OUTLINE);
    auto list =
        add(UI_LIST, WC_LISTBOXW, L"",
            WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_NODATA | LBS_NOINTEGRALHEIGHT);
    name(list, L"Page thumbnails");
    auto treeControl = add(UI_TREE, WC_TREEVIEWW, L"",
                           WS_TABSTOP | TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT | TVS_SHOWSELALWAYS |
                               TVS_DISABLEDRAGDROP);
    TreeView_SetExtendedStyle(treeControl, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    name(treeControl, L"Document bookmarks");
    label(UI_NO_TREE, L"No bookmarks", SS_CENTER);
    canvas = add(UI_CANVAS, WC_STATICW, L"Document", WS_TABSTOP | SS_NOTIFY | WS_HSCROLL | WS_VSCROLL);
    SetWindowSubclass(canvas, documentProc, 1, DWORD_PTR(this));
    if (acc) {
        // This focusable pane displays pixels. The separate Current Page Text
        // command exposes a native text provider for the readable page.
        VARIANT value{};
        value.vt = VT_I4;
        value.lVal = ROLE_SYSTEM_PANE;
        acc->SetHwndProp(canvas, OBJID_CLIENT, CHILDID_SELF, PROPID_ACC_ROLE, value);
        value.lVal = UIA_PaneControlTypeId;
        acc->SetHwndProp(canvas, OBJID_CLIENT, CHILDID_SELF, ControlType_Property_GUID, value);
        value.vt = VT_BOOL;
        value.boolVal = VARIANT_TRUE;
        acc->SetHwndProp(canvas, OBJID_CLIENT, CHILDID_SELF, IsKeyboardFocusable_Property_GUID, value);
    }
    TOOLINFOW linkTip{sizeof(linkTip)};
    linkTip.hwnd = hwnd;
    linkTip.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    linkTip.uId = UINT_PTR(canvas);
    linkTip.lpszText = LPSTR_TEXTCALLBACKW;
    SendMessageW(tips, TTM_ADDTOOLW, 0, LPARAM(&linkTip));
    label(UI_HEADING, APP_NAME, SS_CENTER);
    button(UI_OPEN);
    label(UI_HINT, L"or drop a PDF here", SS_CENTER);
    label(UI_STATUS, L"Ready");
    label(UI_POSITION, L"", SS_RIGHT);
    button(C_CANCEL);
    dpi = GetDpiForWindow(hwnd);
    refreshTheme(systemTheme());
    creating = false;
    setDpi(GetDpiForWindow(hwnd));
    syncControls(true);
    updateRecent();
}
void Window::placeControls() {
    if (creating || repositioning || IsIconic(hwnd))
        return;
    repositioning = true;
    RECT client{};
    GetClientRect(hwnd, &client);
    int w = client.right, h = client.bottom;
    bool narrow = w < unit(755);
    bool toolbar = !full;
    int button = unit(narrow ? 29 : 34), space = unit(narrow ? 3 : 7), pad = unit(narrow ? 6 : 13);
    int y = unit(7), bh = unit(32), editHeight = unit(24);
    barH = toolbar ? unit(47) : 0;
    findH = findBar && loaded() ? unit(43) : 0;
    int editH = editor.active && toolbar && loaded() ? unit(45) : 0;
    statusH = (full && !io.active() && phase != Phase::Opening && !cancelPending) ? 0 : unit(29);
    sideW = panel != Panel::Hidden && loaded() ? std::min(w / 3, unit(207)) : 0;
    top = barH + findH + editH;
    int canvasH = std::max(1, h - top - statusH);
    int openWidth = narrow ? button : unit(79);
    int pageWidth = unit(loaded() && doc.pages > 99999 ? 74 : 51);
    int totalWidth = unit(loaded() && doc.pages > 99999 ? 80 : loaded() && doc.pages > 999 ? 61 : 49);
    int zoomWidth = unit(narrow ? 57 : 69);
    move(item(C_SIDEBAR), pad, y, button, bh, toolbar);
    move(item(C_OPEN), pad + button + space, y, openWidth, bh, toolbar);
    int right = w - pad - 2 * button - space;
    move(item(C_FIND), right, y, button, bh, toolbar);
    move(item(C_PRINT), right + button + space, y, button, bh, toolbar);
    int editorWidth = w < unit(790) ? button : unit(79);
    right -= editorWidth + space;
    move(item(C_EDIT), right, y, editorWidth, bh, toolbar);
    int left = pad + button + openWidth + 2 * space;
    int centerW = 6 * button + pageWidth + totalWidth + zoomWidth + 9 * space;
    int x = std::max(left, (w - centerW) / 2);
    if (x + centerW > right)
        x = std::max(left, right - centerW);
    auto place = [&](int id, int width, bool field = false, bool show = true) {
        move(item(id), x, field ? y + (bh - editHeight) / 2 : y, width, field ? editHeight : bh,
             toolbar && show);
        x += width + space;
    };
    place(C_PREV, button);
    place(UI_PAGE, pageWidth, true);
    place(UI_TOTAL, totalWidth);
    place(C_NEXT, button);
    x += space;
    place(C_MINUS, button);
    place(UI_ZOOM, zoomWidth, true);
    place(C_PLUS, button);
    bool fitButtons = x + button * 2 + space <= right;
    place(C_FIT, button, false, fitButtons);
    place(C_WIDTH, button, false, fitButtons);
    // Retain the full set of commands in a narrow window. Keep as many
    // labels as fit, starting with Save as and the primary editing tools.
    constexpr int labelWidth[]{85, 99, 99, 106, 78, 77, 98, 126, 126, 0, 0, 92};
    std::array<int, C_SAVE_EDIT - C_PICK + 1> widths;
    widths.fill(button);
    int gap = unit(3), extra = unit(narrow ? 4 : 10);
    int available = w - 2 * pad - int(widths.size()) * (button + gap) - extra * 3;
    for (int id : {C_SAVE_EDIT, C_PICK, C_ADD_TEXT, C_HIGHLIGHT, C_INK, C_REWRITE, C_DELETE_PAGE,
                   C_ROTATE_PAGE, C_REMOVE, C_STYLE}) {
        int width = unit(labelWidth[id - C_PICK]);
        if (available >= width - button) {
            available -= width - button;
            widths[id - C_PICK] = width;
        }
    }
    int ex = pad;
    for (int id = C_PICK; id <= C_SAVE_EDIT; ++id) {
        if (id == C_REMOVE || id == C_ROTATE_PAGE)
            ex += extra;
        if (id == C_UNDO)
            ex = w - pad - widths.back() - 2 * button - gap * 2;
        int width = widths[id - C_PICK];
        move(item(id), ex, barH + findH + (editH - bh) / 2, width, bh, editH > 0);
        ex += width + gap;
    }
    bool finding = findH > 0;
    int fy = barH + (findH - bh) / 2;
    int fieldW = std::clamp(w / 3, unit(136), unit(324));
    int fx = pad;
    move(item(UI_FIND), fx, barH + (findH - editHeight) / 2, fieldW, editHeight, finding);
    fx += fieldW + space;
    for (int id : {C_PREV_MATCH, C_NEXT_MATCH}) {
        move(item(id), fx, fy, button, bh, finding);
        fx += button + space;
    }
    move(item(UI_CASE), fx + space, fy, unit(109), bh, finding);
    fx += unit(119) + space;
    move(item(UI_FIND_STATE), fx, fy, w - fx - button - pad * 2, bh, finding);
    move(item(C_HIDE_FIND), w - pad - button, fy, button, bh, finding);
    bool side = sideW > 0;
    int tabs = unit(45), half = (sideW - unit(14)) * 2 / 5;
    move(item(C_PAGES), unit(5), top + unit(6), half, bh, side);
    move(item(C_OUTLINE), unit(9) + half, top + unit(6), sideW - half - unit(14), bh, side);
    move(item(UI_LIST), 0, top + tabs, sideW - 1, canvasH - tabs, side && panel == Panel::Pages);
    move(item(UI_TREE), unit(3), top + tabs, sideW - unit(6), canvasH - tabs,
         side && panel == Panel::Outline && !tree.empty());
    move(item(UI_NO_TREE), unit(5), top + tabs, sideW - unit(10), unit(40),
         side && panel == Panel::Outline && tree.empty());
    move(canvas, sideW, top, w - sideW, canvasH, loaded());
    int mid = top + canvasH / 2;
    bool empty = !loaded(), compact = canvasH < unit(300);
    move(item(UI_HEADING), w / 2 - unit(145), mid - unit(compact ? 63 : 27), unit(290), unit(40), empty);
    move(item(UI_OPEN), w / 2 - unit(79), mid + unit(compact ? -12 : 38), unit(158), unit(43), empty);
    move(item(UI_HINT), w / 2 - unit(135), mid + unit(compact ? 40 : 90), unit(270), unit(24), empty);
    bool task = io.active() || phase == Phase::Opening || find.active || cancelPending ||
                editor.task == EditTask::Save || editor.task == EditTask::Revise;
    int posWidth = loaded() ? std::min(w / 2, unit(228)) : 0;
    int stopWidth = task ? unit(83) : 0;
    move(item(UI_STATUS), pad, h - statusH + 1, w - 2 * pad - posWidth - stopWidth, statusH - 1, statusH > 0);
    move(item(C_CANCEL), w - pad - posWidth - stopWidth, h - statusH + unit(2), stopWidth, unit(25),
         statusH > 0 && task);
    move(item(UI_POSITION), w - pad - posWidth, h - statusH + 1, posWidth, statusH - 1,
         statusH > 0 && loaded());
    repositioning = false;
    resizeCanvas();
    InvalidateRect(hwnd, nullptr, FALSE);
    ensureCurrentThumb();
}
void Window::paintFrame(HDC dc) {
    RECT c{};
    GetClientRect(hwnd, &c);
    int w = c.right, h = c.bottom;
    fill(dc, c, colors.surface);
    if (barH)
        fill(dc, {0, barH - 1, w, barH}, colors.line);
    if (findH || editor.active) {
        fill(dc, {0, barH, w, top - 1}, colors.chrome);
        if (findH && editor.active)
            fill(dc, {0, barH + findH - 1, w, barH + findH}, colors.line);
        fill(dc, {0, top - 1, w, top}, colors.line);
    }
    if (sideW) {
        fill(dc, {0, top, sideW, h - statusH}, colors.surface);
        fill(dc, {sideW - 1, top, sideW, h - statusH}, colors.line);
        fill(dc, {0, top + unit(45) - 1, sideW, top + unit(45)}, colors.line);
    }
    if (!loaded()) {
        int height = h - top - statusH;
        fill(dc, {0, top, w, h - statusH}, colors.chrome);
        if (height >= unit(300)) {
            int sz = unit(82);
            DrawIconEx(dc, (w - sz) / 2, top + height / 2 - unit(125), illustration, sz, sz, 0, nullptr,
                       DI_NORMAL);
        }
    }
    if (statusH) {
        fill(dc, {0, h - statusH, w, h}, colors.chrome);
        fill(dc, {0, h - statusH, w, h - statusH + 1}, colors.line);
    }
}
void Window::drawButton(const DRAWITEMSTRUCT& d) {
    int id = int(d.CtlID);
    auto b = describe(id);
    if (!b)
        return;
    auto dc = d.hDC;
    RECT r = d.rcItem;
    bool disabled = d.itemState & ODS_DISABLED;
    bool primary = id == UI_OPEN || (id == C_SAVE_EDIT && !disabled);
    bool editBar = id >= C_PICK && id <= C_SAVE_EDIT;
    bool pressed = (d.itemState & ODS_SELECTED) || (id == C_SIDEBAR && panel != Panel::Hidden) ||
                   (editor.active && (id == C_EDIT || id == editor.tool)) || (id == C_FIND && findBar) ||
                   (id == C_PAGES && panel == Panel::Pages) || (id == C_OUTLINE && panel == Panel::Outline) ||
                   (ready() && ((id == C_FIT && layout.opts.fit == Fit::Page) ||
                                (id == C_WIDTH && layout.opts.fit == Fit::Width)));
    bool over = hovered == id && !disabled;
    bool tinted = (pressed || over) && !disabled;
    bool light = id == C_HIDE_FIND || id == C_PREV_MATCH || id == C_NEXT_MATCH || id == C_CANCEL || primary;
    fill(dc, r, light || editBar ? colors.chrome : colors.surface);
    COLORREF fg = disabled && !primary                     ? colors.disabled
                  : primary || (tinted && colors.contrast) ? colors.onAccent
                  : pressed                                ? colors.accent
                                                           : colors.text;
    if (primary || tinted) {
        auto bg = primary   ? (over ? colors.accentHover : colors.accent)
                  : pressed ? colors.active
                            : colors.hover;
        rounded(dc, r, unit(primary ? 13 : 9), bg);
    }
    if (((id == C_OPEN || id == C_EDIT || editBar) && r.right >= unit(72)) || id == UI_OPEN) {
        int iconLeft = id == UI_OPEN ? unit(24) : unit(6);
        RECT icon{iconLeft, 0, iconLeft + unit(21), r.bottom};
        drawLabel(dc, fonts.icons, fg, icon, {&b->glyph, 1});
        RECT text = r;
        text.left = icon.right + unit(id == UI_OPEN ? 10 : 5);
        auto label = id == C_EDIT && editor.active ? L"Done" : b->label;
        drawLabel(dc, fonts.strong, fg, text, label, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    } else if (id == C_WIDTH) {
        int x = r.right / 2, y = r.bottom / 2, half = unit(8), inner = unit(5), stem = unit(6);
        auto pen = CreatePen(PS_SOLID, std::max(1, unit(1)), fg);
        auto old = SelectObject(dc, pen);
        for (int sign : {-1, 1}) {
            MoveToEx(dc, x + sign * half, y - stem, nullptr);
            LineTo(dc, x + sign * half, y + stem + 1);
            MoveToEx(dc, x + sign * unit(2), y - unit(3), nullptr);
            LineTo(dc, x + sign * inner, y);
            LineTo(dc, x + sign * unit(2), y + unit(3));
        }
        MoveToEx(dc, x - inner, y, nullptr);
        LineTo(dc, x + inner + 1, y);
        SelectObject(dc, old);
        DeleteObject(pen);
    } else if (b->glyph)
        drawLabel(dc, fonts.icons, fg, r, {&b->glyph, 1});
    else
        drawLabel(dc, fonts.strong, fg, r, b->label);
    if ((d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT)) {
        InflateRect(&r, -unit(3), -unit(3));
        DrawFocusRect(dc, &r);
    }
}

void Window::syncControls(bool resetFields) {
    bool valid = ready(), has = loaded();
    auto enable = [&](int id, bool state) {
        if (IsWindowEnabled(item(id)) != BOOL(state))
            EnableWindow(item(id), state);
    };
    for (int id : {C_SIDEBAR, UI_PAGE, UI_ZOOM, C_MINUS, C_PLUS, C_FIT, C_WIDTH, C_FIND, UI_FIND,
                   C_PREV_MATCH, C_NEXT_MATCH, UI_CASE, C_PAGES, C_OUTLINE, UI_TREE, UI_LIST})
        enable(id, valid);
    enable(C_OPEN, !io.active() && phase != Phase::Closing && !editor.busy());
    enable(UI_OPEN, !io.active() && phase != Phase::Closing);
    enable(C_PREV, valid && layout.page > 0);
    enable(C_NEXT, valid && layout.page + 1 < doc.pages);
    enable(C_PRINT, valid && doc.canPrint && !io.active() && !editor.busy());
    for (int id = C_EDIT; id <= C_SAVE_EDIT; ++id) {
        enable(id, editEnabled(id));
        auto label = std::wstring(describe(id)->label);
        if (id == C_EDIT)
            label = editor.active ? L"Done editing" : L"Edit PDF";
        else if (editor.active && editor.tool == id)
            label += L", selected";
        name(item(id), label);
        InvalidateRect(item(id), nullptr, FALSE);
    }
    enable(C_CANCEL, !taskCancel && !cancelPending);
    changingEdit = true;
    std::wstring number = has ? std::to_wstring(layout.page + 1) : L"0";
    std::wstring count = has ? std::to_wstring(doc.pages) : L"";
    std::wstring scale = L"—";
    if (has) {
        double percentage = layout.frame(layout.page).zoom * 100;
        if (percentage < .1)
            scale = L"<0.1%";
        else if (percentage < 10 && percentage != std::floor(percentage)) {
            wchar_t buf[32]{};
            swprintf(buf, 32, L"%.1f%%", percentage);
            scale = buf;
        } else
            scale = std::to_wstring(int(std::round(percentage))) + L"%";
    }
    if (resetFields || GetFocus() != item(UI_PAGE))
        setText(item(UI_PAGE), number);
    setText(item(UI_TOTAL), has ? L"/ " + count : L"/ 0");
    if (resetFields || GetFocus() != item(UI_ZOOM))
        setText(item(UI_ZOOM), scale);
    std::wstring pos = has ? L"Page " + number + L" / " + count + L"      " + scale : L"";
    setText(item(UI_POSITION), pos);
    if (controlText(canvas) != L"Document  " + pos) {
        SetWindowTextW(canvas, (L"Document  " + pos).c_str());
        name(canvas, L"PDF document. " + pos + L". Use Page Up and Page Down to move.");
        NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, canvas, OBJID_CLIENT, CHILDID_SELF);
    }
    changingEdit = false;
    name(item(C_SIDEBAR), panel == Panel::Hidden ? L"Show sidebar" : L"Hide sidebar");
    name(item(C_PAGES), panel == Panel::Pages ? L"Pages, selected" : L"Pages");
    name(item(C_OUTLINE), panel == Panel::Outline ? L"Bookmarks, selected" : L"Bookmarks");
    name(item(C_FIT), valid && layout.opts.fit == Fit::Page ? L"Fit page, selected" : L"Fit page");
    name(item(C_WIDTH), valid && layout.opts.fit == Fit::Width ? L"Fit width, selected" : L"Fit width");
    for (int id : {C_SIDEBAR, C_FIT, C_WIDTH, C_FIND, C_PAGES, C_OUTLINE})
        InvalidateRect(item(id), nullptr, FALSE);
    updateStatus();
}
void Window::updateStatus() {
    std::wstring value;
    if (phase == Phase::Closing)
        value = L"Closing document…";
    else if (cancelPending || taskCancel)
        value = L"Canceling… Waiting for the current operation.";
    else if (phase == Phase::Opening)
        value = L"Opening " + nameOf(openingPath) + L"…";
    else if (phase == Phase::Password)
        value = L"Waiting for a password";
    else if (stoppingSearch && !find.active)
        value = L"Canceling search…";
    else if (io.active())
        value = ioStatus;
    else if (editor.task == EditTask::Save)
        value = L"Saving and checking the edited PDF…";
    else if (editor.task == EditTask::Revise)
        value = L"Applying edit…";
    else if (editor.task == EditTask::Inspect)
        value = L"Reading selected text…";
    else if (!hoverText.empty())
        value = hoverText;
    else if (find.active)
        value =
            L"Searching page " + std::to_wstring(find.page + 1) + L" of " + std::to_wstring(doc.pages) + L"…";
    else if (!message.empty())
        value = message;
    else if (renderPending)
        value = L"Rendering…";
    else if (editor.active)
        value = editHint();
    else if (editor.dirty())
        value = L"Unsaved changes. Press Ctrl+S to save an edited copy.";
    else if (loaded() && (!doc.canCopy || !doc.canPrint || doc.lowResolution)) {
        if (!doc.canCopy)
            value = L"Copy restricted. ";
        if (!doc.canPrint)
            value += L"Printing restricted.";
        else if (doc.lowResolution)
            value += L"Low-resolution printing only.";
    } else if (loaded())
        value = hand ? L"Hand tool" : L"Select text";
    else
        value = L"Ready";
    setText(item(UI_STATUS), value);
    setText(item(UI_FIND_STATE), find.hint);
}
void Window::status(std::wstring text) {
    message = std::move(text);
    updateStatus();
}

void Window::updateRecent() {
    settings = prefs.load();
    recentPaths.clear();
    HMENU recent = GetSubMenu(GetSubMenu(menu, 0), 2);
    if (!recent)
        return;
    while (GetMenuItemCount(recent) > 0)
        DeleteMenu(recent, 0, MF_BYPOSITION);
    if (settings.recent) {
        for (auto& entry : settings.entries) {
            std::wstring label;
            auto view =
                entry.path.size() > 90 ? L"…" + entry.path.substr(entry.path.size() - 89) : entry.path;
            for (auto ch : view) {
                if (ch == L'&')
                    label.push_back(ch);
                label.push_back(ch < 32 ? L' ' : ch);
            }
            AppendMenuW(recent, MF_STRING, C_RECENT + recentPaths.size(), label.c_str());
            recentPaths.push_back(entry.path);
        }
    }
    if (recentPaths.empty())
        AppendMenuW(recent, MF_STRING | MF_GRAYED, 0,
                    settings.recent ? L"No recent files" : L"History is off");
    AppendMenuW(recent, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(recent, MF_STRING | (!settings.entries.empty() ? MF_ENABLED : MF_GRAYED), C_CLEAR,
                L"&Clear History");
    menuStyle.recent(recent);
}
void Window::refreshMenu() {
    auto enable = [&](int id, bool on) {
        EnableMenuItem(menu, id, MF_BYCOMMAND | (on ? MF_ENABLED : MF_GRAYED));
    };
    auto checkItem = [&](int id, bool on) {
        CheckMenuItem(menu, id, MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
    };
    for (int id = C_RELOAD; id <= C_ZOOM; ++id)
        enable(id, ready());
    enable(C_OPEN, !io.active() && phase != Phase::Closing && !editor.busy());
    enable(C_RELOAD, ready() && !io.active() && !editor.busy());
    enable(C_SAVE, ready() && !io.active() && !editor.busy());
    enable(C_PRINT, ready() && doc.canPrint && !io.active() && !editor.busy());
    for (int id = C_EDIT; id <= C_SAVE_EDIT; ++id)
        enable(id, editEnabled(id));
    checkItem(C_EDIT, editor.active);
    for (int id : {C_PICK, C_ADD_TEXT, C_HIGHLIGHT, C_INK})
        checkItem(id, editor.active && id == editor.tool);
    enable(C_COPY, ready() && doc.canCopy && (selection.valid() || find.match));
    for (int id : {C_COPY_PAGE, C_TEXT, C_SELECT})
        enable(id, ready() && doc.canCopy);
    enable(C_PREV, ready() && layout.page > 0);
    enable(C_FIRST, ready() && layout.page > 0);
    enable(C_NEXT, ready() && layout.page + 1 < doc.pages);
    enable(C_LAST, ready() && layout.page + 1 < doc.pages);
    enable(C_BACK, ready() && history.canBack());
    enable(C_FORWARD, ready() && history.canForward());
    enable(C_CLOSE, loaded() || phase == Phase::Opening);
    enable(C_EXIT, true);
    enable(C_PREFS, true);
    enable(C_FULLSCREEN, loaded() || full);
    enable(C_CANCEL, io.active() || phase == Phase::Opening || find.active || editor.busy());
    checkItem(C_FIT, layout.opts.fit == Fit::Page);
    checkItem(C_WIDTH, layout.opts.fit == Fit::Width);
    checkItem(C_ACTUAL, layout.opts.fit == Fit::Manual && layout.opts.zoom == 1.);
    checkItem(C_SIDEBAR, panel != Panel::Hidden);
    checkItem(C_PAGES, panel == Panel::Pages);
    checkItem(C_OUTLINE, panel == Panel::Outline);
    checkItem(C_CONTINUOUS, layout.opts.continuous);
    checkItem(C_SINGLE, !layout.opts.continuous);
    checkItem(C_SELECT_TOOL, !hand && !editor.active);
    checkItem(C_HAND, hand);
    checkItem(C_FULLSCREEN, full);
}
void Window::focusField(int id) {
    if (full && (id == UI_PAGE || id == UI_ZOOM))
        fullscreen();
    SetFocus(item(id));
    SendMessageW(item(id), EM_SETSEL, 0, -1);
}
void Window::initial(const std::wstring& path) {
    if (!path.empty()) {
        try {
            beginOpen(path);
            return;
        } catch (const Problem& e) {
            phase = Phase::Failed;
            status(L"Could not open the PDF.");
            alert(hwnd, e.message);
        }
    }
    SetFocus(item(UI_OPEN));
}
LRESULT CALLBACK Window::controlProc(HWND child, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
    auto& app = *reinterpret_cast<Window*>(data);
    int id = GetDlgCtrlID(child);
    if (m == WM_MOUSEMOVE && describe(id) && app.hovered != id) {
        app.hovered = id;
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, child};
        TrackMouseEvent(&track);
        InvalidateRect(child, nullptr, FALSE);
    }
    if (m == WM_MOUSELEAVE && describe(id)) {
        if (app.hovered == id)
            app.hovered = 0;
        InvalidateRect(child, nullptr, FALSE);
    }
    if (m == WM_SETFOCUS && (id == UI_PAGE || id == UI_ZOOM))
        PostMessageW(child, EM_SETSEL, 0, -1);
    // The native cue uses the system's gray text, which may be almost the
    // same shade as a dark input. Paint only the empty hint, never the value.
    if (id == UI_FIND && app.colors.dark && (m == WM_PAINT || m == WM_PRINTCLIENT) &&
        !GetWindowTextLengthW(child)) {
        auto result = DefSubclassProc(child, m, w, l);
        HDC dc = w ? HDC(w) : GetDC(child);
        RECT hint{};
        GetClientRect(child, &hint);
        hint.left += LOWORD(SendMessageW(child, EM_GETMARGINS, 0, 0)) + app.unit(2);
        int saved = SaveDC(dc);
        app.colors.paint(dc, app.colors.muted, app.colors.field);
        drawLabel(dc, app.fonts.normal, app.colors.muted, hint, L"Find in document",
                  DT_VCENTER | DT_SINGLELINE | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
        RestoreDC(dc, saved);
        if (!w)
            ReleaseDC(child, dc);
        return result;
    }
    if (id == UI_LIST && (m == WM_VSCROLL || m == WM_MOUSEWHEEL || m == WM_KEYDOWN)) {
        auto result = DefSubclassProc(child, m, w, l);
        if (app.engine.active() && app.running == Kind::Thumbnail)
            app.engine.cancel();
        PostMessageW(app.hwnd, requestWork, 0, 0);
        return result;
    }
    if (m == WM_NCDESTROY)
        RemoveWindowSubclass(child, controlProc, 1);
    return DefSubclassProc(child, m, w, l);
}
LRESULT Window::handle(UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
    case WM_CREATE:
        createControls();
        return 0;
    case WM_SETFOCUS:
        if (!creating)
            SetFocus(loaded() ? canvas : item(UI_OPEN));
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_NCACTIVATE:
    case WM_NCPAINT:
    case WM_PRINT: {
        // Windows draws its light system divider just outside the client
        // area, below the menu. Repaint only that line, leaving the caption,
        // resize frame and other nonclient elements to the window manager.
        auto result = DefWindowProcW(hwnd, msg, w, l);
        if (!creating && colors.dark && !full && !IsIconic(hwnd) &&
            (msg != WM_PRINT || (l & PRF_NONCLIENT)) && (msg != WM_NCACTIVATE || l != -1)) {
            RECT bounds{}, client{};
            POINT origin{};
            if (GetWindowRect(hwnd, &bounds) && GetClientRect(hwnd, &client) &&
                ClientToScreen(hwnd, &origin)) {
                int x = origin.x - bounds.left, y = origin.y - bounds.top;
                auto dc = msg == WM_PRINT ? HDC(w) : GetWindowDC(hwnd);
                if (dc) {
                    auto old = SetDCBrushColor(dc, colors.line);
                    RECT rule{x, y - 1, x + client.right, y};
                    FillRect(dc, &rule, HBRUSH(GetStockObject(DC_BRUSH)));
                    SetDCBrushColor(dc, old);
                    if (msg != WM_PRINT)
                        ReleaseDC(hwnd, dc);
                }
            }
        }
        return result;
    }
    case WM_PRINTCLIENT:
        paintFrame(HDC(w));
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        paintFrame(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MEASUREITEM: {
        auto& d = *reinterpret_cast<MEASUREITEMSTRUCT*>(l);
        if (menuStyle.measure(d, hwnd, dpi))
            return TRUE;
        if (d.CtlID == UI_LIST) {
            d.itemHeight = std::min(255, unit(166));
            return TRUE;
        }
        break;
    }
    case WM_MENUCHAR:
        if (auto result = menuStyle.mnemonic(HMENU(l), LOWORD(w)))
            return result;
        break;
    case WM_DRAWITEM: {
        auto& d = *reinterpret_cast<DRAWITEMSTRUCT*>(l);
        if (menuStyle.draw(d, colors, dpi))
            return TRUE;
        if (d.CtlID == UI_LIST)
            drawThumb(d);
        else
            drawButton(d);
        return TRUE;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORLISTBOX: {
        int id = GetDlgCtrlID(HWND(l));
        if (id == UI_PAGE || id == UI_ZOOM || id == UI_FIND)
            return LRESULT(
                colors.paint(HDC(w), IsWindowEnabled(HWND(l)) ? colors.text : colors.disabled, colors.field));
        bool shaded = id == UI_HEADING || id == UI_HINT || id == UI_STATUS || id == UI_POSITION ||
                      id == UI_CASE || id == UI_FIND_STATE;
        return LRESULT(colors.paint(HDC(w), id == UI_HEADING || id == UI_CASE ? colors.text : colors.muted,
                                    shaded ? colors.chrome : colors.surface));
    }
    case WM_SIZE:
        if (w != SIZE_MINIMIZED)
            placeControls();
        return 0;
    case WM_GETMINMAXINFO: {
        auto mm = reinterpret_cast<MINMAXINFO*>(l);
        mm->ptMinTrackSize = {unit(535), unit(340)};
        return 0;
    }
    case WM_DPICHANGED: {
        auto r = reinterpret_cast<RECT*>(l);
        setDpi(HIWORD(w));
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
    case WM_SETTINGCHANGE:
        // Do not replace the data that Windows is currently using to draw
        // a popup menu. Read the latest preference once the popup is closed.
        if (trackingMenu)
            themePending = true;
        else if (!creating)
            refreshTheme(systemTheme());
        break;
    case WM_ENTERMENULOOP:
        trackingMenu = true;
        break;
    case WM_EXITMENULOOP:
        trackingMenu = false;
        if (themePending && !creating) {
            themePending = false;
            refreshTheme(systemTheme());
        }
        break;
    case WM_DISPLAYCHANGE:
        if (!creating)
            setDpi(GetDpiForWindow(hwnd));
        break;
    case WM_DROPFILES: {
        auto drop = HDROP(w);
        UINT n = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
        std::wstring path;
        if (n == 1) {
            path.resize(DragQueryFileW(drop, 0, nullptr, 0) + 1);
            path.resize(DragQueryFileW(drop, 0, path.data(), UINT(path.size())));
        }
        DragFinish(drop);
        if (n != 1)
            alert(hwnd, L"Drop one PDF at a time. Use Ctrl+N to open another window.");
        else
            beginOpen(path);
        return 0;
    }
    case WM_INITMENU:
        if (!creating) {
            updateRecent();
            refreshMenu();
        }
        return 0;
    case WM_NOTIFY:
        if (l && reinterpret_cast<NMHDR*>(l)->hwndFrom == tips &&
            reinterpret_cast<NMHDR*>(l)->code == TTN_GETDISPINFOW) {
            auto data = reinterpret_cast<NMTTDISPINFOW*>(l);
            if (data->hdr.idFrom == UINT_PTR(canvas))
                data->lpszText = hoverText.data();
            return 0;
        }
        if (!creating)
            notify(reinterpret_cast<NMHDR*>(l));
        return 0;
    case WM_COMMAND: {
        if (creating)
            return 0;
        int id = LOWORD(w), code = HIWORD(w);
        if (id == UI_PAGE || id == UI_ZOOM) {
            if (code == EN_KILLFOCUS && !changingEdit)
                syncControls(true);
            return 0;
        }
        if (id == UI_FIND || id == UI_CASE) {
            if (!changingEdit &&
                ((id == UI_FIND && code == EN_CHANGE) || (id == UI_CASE && code == BN_CLICKED))) {
                cancelSearch(true);
                find.query.clear();
            }
            return 0;
        }
        if (id == UI_LIST && code == LBN_SELCHANGE && ready()) {
            int index = int(SendMessageW(item(UI_LIST), LB_GETCURSEL, 0, 0));
            if (index >= 0 && index != layout.page)
                navigate(index);
            return 0;
        }
        if (!l || code == BN_CLICKED)
            command(id);
        return 0;
    }
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        if (ready()) {
            wheel(w, l, msg == WM_MOUSEHWHEEL);
        }
        return 0;
    case WM_TIMER:
        if (w == settleTimer) {
            KillTimer(hwnd, settleTimer);
            moving = false;
            pump();
            return 0;
        }
        break;
    case requestWork:
        pump();
        return 0;
    case engineDone:
        completed();
        return 0;
    case ioNeedsPage:
        if (auto job = io.takeRequest()) {
            if (ready() && !taskCancel)
                enqueue(std::move(*job));
            else
                io.cancel();
        }
        return 0;
    case ioProgress:
        if (io.active()) {
            ioStatus = io.isPrinting()
                           ? L"Printing page " + std::to_wstring(w) + L" of " + std::to_wstring(l) + L"…"
                           : L"Saving copy… " + std::to_wstring(w) + L"%";
            updateStatus();
        }
        return 0;
    case ioDone:
        finishIo();
        return 0;
    case WM_CLOSE:
        close(true);
        return 0;
    case WM_ENDSESSION:
        if (w)
            saveState(true);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        break;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}
} // namespace pdf
