#pragma once
#include <windows.h>
#include <oleacc.h>
#include <map>
#include <string>
#include <vector>

namespace pdf {
enum class ThemeMode { Light, Dark, Contrast };
ThemeMode systemTheme();

struct Theme {
    bool contrast{}, dark{};
    COLORREF surface{}, paper{}, chrome{}, canvas{}, line{}, pageEdge{}, text{}, muted{}, disabled{}, hover{},
        accent{}, onAccent{}, accentHover{}, active{}, field{};
    explicit Theme(ThemeMode mode = ThemeMode::Light);
    void frame(HWND window) const;
    void control(HWND child) const;
    HBRUSH paint(HDC dc, COLORREF fg, COLORREF bg) const;
};

// Keep real HMENUs, labels, command IDs and keyboard navigation. The item data
// supplies accessible names to Windows while we paint dark menu backgrounds.
class MenuStyle {
    struct Entry {
        MSAAMENUINFO accessible{};
        std::wstring title;
        bool bar{}, separator{}, submenu{};
    };
    HBRUSH brush{};
    bool dark{};
    std::map<HMENU, std::vector<Entry>> entries;
    void style(HMENU menu, bool bar, bool custom);

  public:
    MenuStyle() = default;
    MenuStyle(const MenuStyle&) = delete;
    ~MenuStyle();
    void update(HMENU menu, const Theme& colors);
    void recent(HMENU menu);
    bool measure(MEASUREITEMSTRUCT& item, HWND window, int dpi);
    bool draw(const DRAWITEMSTRUCT& item, const Theme& colors, int dpi);
    LRESULT mnemonic(HMENU menu, wchar_t key) const;
};
} // namespace pdf
