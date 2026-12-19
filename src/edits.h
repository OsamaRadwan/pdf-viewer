#pragma once
#include "core.h"
#include <windows.h>

namespace pdf {
// Page coordinates are fractions of the cropped, intrinsically rotated page.
// The window's temporary view rotation is separate from a saved page rotation.
enum class EditKind { Text, Move, Remove, Highlight, Ink, Rotate, DeletePage };
enum class Typeface { Original, Sans, Bold, Serif, Mono };
struct Element {
    int index = -1;
    bool image{};
    Box bounds;
    bool valid() const { return index >= 0; }
};
struct TextSpec {
    std::wstring text;
    float points = 14;
    COLORREF color = RGB(0, 0, 0);
    Typeface face = Typeface::Sans;
    std::wstring originalFont;
};
constexpr size_t maxEdits = 512, maxStroke = 4096, maxEditText = 2048;
struct Edit {
    EditKind kind{};
    int page{};
    Element target;
    Point from{}, to{};
    int viewRotation{};
    TextSpec label;
    std::vector<Point> stroke;
    COLORREF color = RGB(0, 96, 200);
    float thickness = 2;
};
// Only the small, immutable operations are shared with the engine thread.
// History never holds a raster, a PDF handle or a copy of the input file.
using Revision = std::vector<std::shared_ptr<const Edit>>;
} // namespace pdf
