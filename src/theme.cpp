#include "ui.h"
#include <dwmapi.h>
#include <uxtheme.h>
#include <cwctype>

namespace pdf {
ThemeMode systemTheme() {
    HIGHCONTRASTW hc{sizeof(hc)};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON))
        return ThemeMode::Contrast;

    // The taskbar and apps can have different modes in Windows Custom mode.
    DWORD light = 1, size = sizeof(light);
    auto result =
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return result == ERROR_SUCCESS && size == sizeof(light) && light == 0 ? ThemeMode::Dark
                                                                          : ThemeMode::Light;
}

Theme::Theme(ThemeMode mode) : contrast(mode == ThemeMode::Contrast), dark(mode == ThemeMode::Dark) {
    auto color = [&](int sys, COLORREF day, COLORREF night) {
        return contrast ? GetSysColor(sys) : dark ? night : day;
    };
    surface = color(COLOR_WINDOW, RGB(255, 255, 255), RGB(38, 40, 43));
    chrome = color(COLOR_WINDOW, RGB(248, 250, 251), RGB(31, 33, 36));
    canvas = color(COLOR_APPWORKSPACE, RGB(231, 235, 239), RGB(21, 22, 24));
    line = color(COLOR_WINDOWTEXT, RGB(214, 221, 226), RGB(65, 69, 74));
    text = color(COLOR_WINDOWTEXT, RGB(28, 42, 52), RGB(242, 245, 248));
    muted = color(COLOR_WINDOWTEXT, RGB(84, 99, 110), RGB(191, 199, 206));
    disabled = color(COLOR_GRAYTEXT, RGB(155, 165, 175), RGB(132, 140, 149));
    field = color(COLOR_WINDOW, RGB(255, 255, 255), RGB(51, 54, 58));
    accent = color(COLOR_HIGHLIGHT, RGB(0, 111, 106), RGB(105, 222, 208));
    accentHover = color(COLOR_HIGHLIGHT, RGB(0, 92, 89), RGB(140, 232, 221));
    onAccent = color(COLOR_HIGHLIGHTTEXT, RGB(255, 255, 255), RGB(6, 40, 39));
    hover = color(COLOR_HIGHLIGHT, RGB(232, 238, 240), RGB(57, 61, 66));
    active = color(COLOR_HIGHLIGHT, RGB(216, 240, 237), RGB(20, 71, 68));
    pageEdge = color(COLOR_WINDOWTEXT, RGB(192, 201, 207), RGB(8, 9, 10));
    // This is the paper behind PDF content, including unpainted page areas.
    paper = RGB(255, 255, 255);
}

void Theme::frame(HWND window) const {
    BOOL useDark = dark;
    DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &useDark, sizeof(useDark));
}

void Theme::control(HWND child) const {
    if (!child)
        return;
    wchar_t type[64]{};
    GetClassNameW(child, type, 64);
    bool edit = !lstrcmpiW(type, WC_EDITW);
    bool combo = !lstrcmpiW(type, WC_COMBOBOXW);
    bool tree = !lstrcmpiW(type, WC_TREEVIEWW);
    const wchar_t* style = nullptr;
    if (dark)
        style = combo || (edit && !(GetWindowLongPtrW(child, GWL_STYLE) & WS_VSCROLL)) ? L"DarkMode_CFD"
                                                                                       : L"DarkMode_Explorer";
    else if (!contrast && tree)
        style = L"Explorer";
    SetWindowTheme(child, style, nullptr);
    if (tree) {
        TreeView_SetBkColor(child, surface);
        TreeView_SetTextColor(child, text);
        TreeView_SetLineColor(child, muted);
        if (auto tip = TreeView_GetToolTips(child))
            SetWindowTheme(tip, dark ? L"DarkMode_Explorer" : nullptr, nullptr);
    }
}

HBRUSH Theme::paint(HDC dc, COLORREF fg, COLORREF bg) const {
    SetTextColor(dc, fg);
    SetBkColor(dc, bg);
    SetDCBrushColor(dc, bg);
    return HBRUSH(GetStockObject(DC_BRUSH));
}

namespace {
// Match the user's menu font and the DPI of the monitor that owns the window.
struct MenuFont {
    HFONT font{};
    explicit MenuFont(int dpi) {
        NONCLIENTMETRICSW metrics{sizeof(metrics)};
        if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi))
            font = CreateFontIndirectW(&metrics.lfMenuFont);
    }
    ~MenuFont() {
        if (font)
            DeleteObject(font);
    }
};
} // namespace

MenuStyle::~MenuStyle() {
    if (brush)
        DeleteObject(brush);
}

void MenuStyle::style(HMENU menu, bool bar, bool custom) {
    MENUINFO info{sizeof(info), MIM_BACKGROUND};
    info.hbrBack = custom ? brush : nullptr;
    SetMenuInfo(menu, &info);
    int count = GetMenuItemCount(menu);
    if (count < 1)
        return;
    auto& list = entries[menu];
    if (custom)
        list.resize(count);
    for (int i = 0; i < count; ++i) {
        MENUITEMINFOW item{sizeof(item), MIIM_FTYPE | MIIM_SUBMENU | MIIM_STRING};
        if (!GetMenuItemInfoW(menu, i, TRUE, &item))
            continue;
        if (dark && item.hSubMenu)
            style(item.hSubMenu, false, custom);
        if (size_t(i) >= list.size())
            continue;
        auto& e = list[i];
        if (custom) {
            e.bar = bar;
            e.submenu = bool(item.hSubMenu);
            e.separator = item.fType & MFT_SEPARATOR;
            if (!e.separator) {
                e.title.resize(item.cch + 1);
                item.dwTypeData = e.title.data();
                item.cch = UINT(e.title.size());
                if (!GetMenuItemInfoW(menu, i, TRUE, &item))
                    continue;
                e.title.resize(item.cch);
                e.accessible = {MSAA_MENU_SIG, item.cch, e.title.data()};
            }
            item.fType |= MFT_OWNERDRAW;
            item.dwItemData = ULONG_PTR(&e);
        } else {
            item.fType &= ~MFT_OWNERDRAW;
            item.dwItemData = 0;
        }
        item.fMask = MIIM_FTYPE | MIIM_DATA;
        SetMenuItemInfoW(menu, i, TRUE, &item);
    }
}

void MenuStyle::update(HMENU menu, const Theme& colors) {
    if (!menu || (colors.dark == dark && bool(brush) == !colors.contrast))
        return;
    if (brush) {
        style(menu, true, false);
        entries.clear();
        DeleteObject(brush);
        brush = nullptr;
    }
    // Keep the bar at the window's DPI in both modes. Reverting it to a stock
    // bar on a secondary monitor can temporarily use the primary monitor's DPI.
    // Leave light popup menus and all contrast menus entirely to Windows.
    dark = colors.dark;
    if (!colors.contrast) {
        brush = CreateSolidBrush(colors.surface);
        if (brush)
            style(menu, true, true);
    }
}

void MenuStyle::recent(HMENU menu) {
    // All old items in this submenu have already been removed by updateRecent.
    if (brush && dark) {
        entries.erase(menu);
        style(menu, false, true);
    }
}

bool MenuStyle::measure(MEASUREITEMSTRUCT& item, HWND window, int dpi) {
    if (item.CtlType != ODT_MENU || !brush || !item.itemData)
        return false;
    auto& e = *reinterpret_cast<const Entry*>(item.itemData);
    auto unit = [dpi](int n) { return MulDiv(n, dpi, 96); };
    MenuFont font(dpi);
    auto dc = GetDC(window);
    auto old = SelectObject(dc, font.font);
    RECT label{};
    DrawTextW(dc, e.title.c_str(), int(e.title.size()), &label, DT_SINGLELINE | DT_CALCRECT);
    SelectObject(dc, old);
    ReleaseDC(window, dc);
    item.itemWidth = e.separator ? 1 : label.right + unit(e.bar ? 6 : 57);
    // Use the stock menu item height. SM_CYMENU includes the divider as well.
    // A change here would reflow the PDF on every light/dark transition.
    item.itemHeight = e.bar ? GetSystemMetricsForDpi(SM_CYMENUSIZE, dpi)
                      : e.separator
                          ? unit(7)
                          : std::max<int>(label.bottom + unit(8), GetSystemMetricsForDpi(SM_CYMENU, dpi));
    return true;
}

bool MenuStyle::draw(const DRAWITEMSTRUCT& item, const Theme& colors, int dpi) {
    if (item.CtlType != ODT_MENU || !brush || !item.itemData)
        return false;
    auto& e = *reinterpret_cast<const Entry*>(item.itemData);
    auto unit = [dpi](int n) { return MulDiv(n, dpi, 96); };
    auto dc = item.hDC;
    auto r = item.rcItem;
    int save = SaveDC(dc);
    bool disabled = item.itemState & (ODS_DISABLED | ODS_GRAYED);
    bool over = (item.itemState & (ODS_SELECTED | ODS_HOTLIGHT)) && !disabled;
    fill(dc, r, over ? colors.hover : colors.surface);
    if (e.separator) {
        int y = (r.top + r.bottom) / 2;
        fill(dc, {r.left + unit(9), y, r.right - unit(9), y + 1}, colors.line);
    } else {
        MenuFont font(dpi);
        auto fg = disabled ? colors.disabled : colors.text;
        UINT style = DT_VCENTER | DT_SINGLELINE | ((item.itemState & ODS_NOACCEL) ? DT_HIDEPREFIX : 0);
        std::wstring_view label(e.title);
        auto tab = label.find(L'\t');
        if (!e.bar) {
            RECT mark = r;
            mark.right = r.left + unit(26);
            if (item.itemState & ODS_CHECKED)
                drawLabel(dc, font.font, disabled ? fg : colors.accent, mark, L"✓");
            // USER draws the system submenu arrow in black after WM_DRAWITEM.
            // Give that glyph a contrasting backing even on dark menus.
            if (e.submenu) {
                int x = r.right - unit(9), y = (r.top + r.bottom) / 2, half = unit(7);
                rounded(dc, {x - half, y - half, x + half, y + half}, unit(7), colors.muted);
            }
            r.left += unit(30);
            r.right -= unit(22);
        }
        drawLabel(dc, font.font, fg, r, label.substr(0, tab), style | (e.bar ? DT_CENTER : DT_LEFT));
        if (tab != label.npos)
            drawLabel(dc, font.font, disabled ? fg : colors.muted, r, label.substr(tab + 1),
                      style | DT_RIGHT);
    }
    RestoreDC(dc, save);
    return true;
}

LRESULT MenuStyle::mnemonic(HMENU menu, wchar_t key) const {
    auto p = entries.find(menu);
    if (p == entries.end())
        return 0;
    for (size_t i = 0; i < p->second.size(); ++i) {
        const auto& label = p->second[i].title;
        for (size_t j = 0; j + 1 < label.size(); ++j) {
            if (label[j] == L'&' && label[++j] != L'&' && towupper(label[j]) == towupper(key))
                return MAKELRESULT(i, MNC_EXECUTE);
        }
    }
    return 0;
}
} // namespace pdf
