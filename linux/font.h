#pragma once
#include "edits.h"
#include <ft2build.h>
#include FT_FREETYPE_H

namespace pdf {
std::wstring visualLine(std::wstring_view input);

// Keep both the font data and the memory face alive until the CMap is complete.
class DeviceFont {
    FT_Library library{};
    FT_Face face{};

  public:
    std::vector<uint8_t> bytes;
    explicit DeviceFont(Typeface type);
    DeviceFont(const DeviceFont&) = delete;
    DeviceFont& operator=(const DeviceFont&) = delete;
    ~DeviceFont();
    uint16_t glyph(wchar_t letter, bool requireZeroWidth = false) const;
};
} // namespace pdf
