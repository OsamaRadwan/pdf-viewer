#include "edit_engine.h"
#include "storage.h"
#include <fpdf_text.h>
#include <cwctype>
#include <cstdio>

#ifdef _WIN32
// Windows 11 provides ICU. The pinned MinGW SDK ships its import library
// without the corresponding headers. These are the stable UTF-16 C entry points.
extern "C" {
struct UBiDi;
UBiDi* ubidi_open();
void ubidi_close(UBiDi*);
void ubidi_setPara(UBiDi*, const wchar_t*, int32_t, uint8_t, uint8_t*, int32_t*);
int32_t ubidi_writeReordered(UBiDi*, wchar_t*, int32_t, uint16_t, int32_t*);
int32_t u_shapeArabic(const wchar_t*, int32_t, wchar_t*, int32_t, uint32_t, int32_t*);
}
#else
#include "../linux/font.h"
#include <QString>
#endif

namespace pdf {
std::vector<int> rtlOrder(FPDF_TEXTPAGE text, int first, int count) {
    auto obj = FPDFText_GetTextObject(text, first);
    FS_MATRIX m{};
    if (!obj || (first > 0 && FPDFText_GetTextObject(text, first - 1) == obj) ||
        !FPDFPageObj_GetMatrix(obj, &m))
        return {};
    std::vector<std::pair<double, int>> letters;
    bool space = false;
    for (int i = first; i < count && FPDFText_GetTextObject(text, i) == obj; ++i) {
        unsigned c = FPDFText_GetUnicode(text, i);
        if (letters.size() >= maxEditText || (c != 32 && !(c >= 0x590 && c <= 0x8ff)) ||
            (c >= 0x660 && c <= 0x669) || (c >= 0x6f0 && c <= 0x6f9))
            return {};
        space |= c == 32;
        double x{}, y{};
        if (!FPDFText_GetCharOrigin(text, i, &x, &y) || !std::isfinite(x * m.a + y * m.b))
            return {};
        letters.emplace_back(-(x * m.a + y * m.b), i);
    }
    if (!space || std::is_sorted(letters.begin(), letters.end()))
        return {};
    std::sort(letters.begin(), letters.end());
    std::vector<int> indices;
    for (auto& letter : letters)
        indices.push_back(letter.second);
    return indices;
}
namespace {
constexpr int units = 1'000'000;
struct Object {
    FPDF_PAGEOBJECT value;
    explicit Object(FPDF_PAGEOBJECT obj) : value(obj) {
        if (!obj)
            fail(L"Could not create this PDF object.");
    }
    Object(const Object&) = delete;
    ~Object() {
        if (value)
            FPDFPageObj_Destroy(value);
    }
    void insert(FPDF_PAGE page, int index = -1) {
        auto obj = value;
        value = nullptr; // PDFium takes ownership on entry.
        if (!(index < 0 ? FPDFPage_InsertObject(page, obj) : FPDFPage_InsertObjectAtIndex(page, obj, index)))
            fail(L"Could not add this object to the page.");
    }
};
Point onPage(FPDF_PAGE page, Point uv) {
    Point p;
    if (!(uv.x >= 0 && uv.y >= 0 && uv.x <= 1 && uv.y <= 1) ||
        !FPDF_DeviceToPage(page, 0, 0, units, units, 0, int(std::round(uv.x * units)),
                           int(std::round(uv.y * units)), &p.x, &p.y) ||
        !std::isfinite(p.x) || !std::isfinite(p.y))
        fail(L"Choose a position on the page.");
    return p;
}
bool toDevice(FPDF_PAGE page, float x, float y, Point& result) {
    int u{}, v{};
    if (!std::isfinite(x) || !std::isfinite(y) ||
        !FPDF_PageToDevice(page, 0, 0, units, units, 0, x, y, &u, &v))
        return false;
    result = {u / double(units), v / double(units)};
    return true;
}
Element inspect(FPDF_PAGE page, int index) {
    auto obj = FPDFPage_GetObject(page, index);
    auto kind = FPDFPageObj_GetType(obj);
    if (kind != FPDF_PAGEOBJ_IMAGE && kind != FPDF_PAGEOBJ_TEXT)
        return {};
    if (kind == FPDF_PAGEOBJ_TEXT) {
        auto mode = FPDFTextObj_GetTextRenderMode(obj);
        if (mode < FPDF_TEXTRENDERMODE_FILL || mode >= FPDF_TEXTRENDERMODE_INVISIBLE)
            return {}; // Leave OCR layers and text clipping masks untouched.
    }
    float l{}, b{}, r{}, t{};
    Point a, z;
    if (!FPDFPageObj_GetBounds(obj, &l, &b, &r, &t) || !toDevice(page, l, t, a) || !toDevice(page, r, b, z))
        return {};
    Box box{float(std::min(a.x, z.x)), float(std::min(a.y, z.y)), float(std::max(a.x, z.x)),
            float(std::max(a.y, z.y))};
    if (box.left >= box.right || box.top >= box.bottom || box.left >= 1 || box.top >= 1 || box.right <= 0 ||
        box.bottom <= 0)
        return {};
    return {index, kind == FPDF_PAGEOBJ_IMAGE, box};
}
FPDF_PAGEOBJECT selected(FPDF_PAGE page, const Element& e) {
    auto current = inspect(page, e.index);
    auto a = current.bounds, b = e.bounds;
    if (!current.valid() || current.image != e.image || std::abs(a.left - b.left) > .0001 ||
        std::abs(a.right - b.right) > .0001 || std::abs(a.top - b.top) > .0001 ||
        std::abs(a.bottom - b.bottom) > .0001)
        fail(L"The selected object changed. Select it again.");
    return FPDFPage_GetObject(page, e.index);
}
void remove(FPDF_PAGE page, FPDF_PAGEOBJECT obj) {
    if (!FPDFPage_RemoveObject(page, obj))
        fail(L"Could not remove the selected object.");
    FPDFPageObj_Destroy(obj);
}
FS_MATRIX matrixOf(FPDF_PAGEOBJECT obj) {
    FS_MATRIX m{};
    if (!FPDFPageObj_GetMatrix(obj, &m) || !std::isfinite(m.a) || !std::isfinite(m.b) ||
        !std::isfinite(m.c) || !std::isfinite(m.d) || !std::isfinite(m.e) || !std::isfinite(m.f))
        fail(L"Cannot read the placement of this object.");
    return m;
}
void setMatrix(FPDF_PAGEOBJECT obj, const FS_MATRIX& m) {
    if (!FPDFPageObj_SetMatrix(obj, &m))
        fail(L"Could not position this object.");
}
std::wstring objectText(FPDF_PAGE page, FPDF_PAGEOBJECT obj) {
    std::unique_ptr<std::remove_pointer_t<FPDF_TEXTPAGE>, decltype(&FPDFText_ClosePage)> text(
        FPDFText_LoadPage(page), FPDFText_ClosePage);
    if (!text)
        fail(L"Cannot read this page's text.");
    auto bytes = FPDFTextObj_GetText(obj, text.get(), nullptr, 0);
    if (bytes < 2 || bytes % 2 || bytes > 2 * (maxEditText + 1))
        return {};
#ifdef _WIN32
    std::wstring value(bytes / 2, 0);
    if (FPDFTextObj_GetText(obj, text.get(), reinterpret_cast<FPDF_WCHAR*>(value.data()), bytes) != bytes)
        return {};
#else
    std::vector<FPDF_WCHAR> raw(bytes / 2);
    if (FPDFTextObj_GetText(obj, text.get(), raw.data(), bytes) != bytes)
        return {};
    auto value = QString::fromUtf16(reinterpret_cast<const char16_t*>(raw.data()), raw.size()).toStdWString();
#endif
    if (!value.empty() && value.back() == 0)
        value.pop_back();
    if (!value.empty() && value[0] >= 0x590 && value[0] <= 0x8ff) {
        int count = FPDFText_CountChars(text.get());
        for (int i = 0; i < count; ++i) {
            if (FPDFText_GetTextObject(text.get(), i) != obj)
                continue;
            auto order = rtlOrder(text.get(), i, count);
            if (order.size() == value.size())
                for (size_t j = 0; j < order.size(); ++j)
                    value[j] = wchar_t(FPDFText_GetUnicode(text.get(), order[j]));
            break;
        }
    }
    return value;
}
std::wstring fontName(FPDF_PAGEOBJECT obj) {
    char name[256]{};
    auto font = FPDFTextObj_GetFont(obj);
    auto len = font ? FPDFFont_GetBaseFontName(font, name, sizeof name) : 0;
    if (!len || len > sizeof name)
        return L"Original";
    std::wstring result;
    for (char c : name) {
        if (!c)
            break;
        result += c >= 32 && c < 127 ? wchar_t(c) : L' ';
    }
    if (result.size() > 7 && result[6] == L'+')
        result.erase(0, 7);
    return result;
}
float matrixScale(const FS_MATRIX& m) {
    float scale = std::hypot(m.c, m.d);
    if (scale < .00001f || scale > 10000.f || !std::isfinite(scale))
        fail(L"This text has an unsupported scale.");
    return scale;
}
bool needsBidi(const std::wstring& text) {
    return std::any_of(text.begin(), text.end(), [](wchar_t c) {
        return (c >= 0x590 && c <= 0x8ff) || (c >= 0xfb1d && c <= 0xfdff) || (c >= 0xfe70 && c <= 0xfefc);
    });
}
// PDF text objects paint glyphs in visual order. Shape Arabic joining forms,
// then resolve direction and mixed numbers without reversing Latin runs.
std::wstring visualOrder(const std::wstring& line) {
    if (!needsBidi(line))
        return line;
#ifdef _WIN32
    int32_t error = 0;
    constexpr uint32_t shapeLetters = 8;
    constexpr uint8_t defaultLtr = 0xfe;
    constexpr uint16_t keepCombiningAndMirror = 1 | 2;
    std::wstring shaped(line.size() * 2 + 4, 0), visual(shaped.size(), 0);
    int n =
        u_shapeArabic(line.data(), int(line.size()), shaped.data(), int(shaped.size()), shapeLetters, &error);
    std::unique_ptr<UBiDi, decltype(&ubidi_close)> bidi(ubidi_open(), ubidi_close);
    if (!bidi || error > 0 || n <= 0)
        fail(L"Could not shape this text.");
    ubidi_setPara(bidi.get(), shaped.data(), n, defaultLtr, nullptr, &error);
    int k =
        ubidi_writeReordered(bidi.get(), visual.data(), int(visual.size()), keepCombiningAndMirror, &error);
    if (error > 0 || k <= 0)
        fail(L"Could not arrange this line of text.");
    visual.resize(k);
    return visual;
#else
    return visualLine(line);
#endif
}
} // namespace

PageEditor::~PageEditor() {
    for (auto font : fonts)
        if (font)
            FPDFFont_Close(font);
}
std::vector<Element> PageEditor::elements(FPDF_PAGE page, const Cancel& stop) {
    std::vector<Element> results;
    int count = FPDFPage_CountObjects(page);
    if (count < 0 || count > 200000)
        fail(L"This page is too complex for object selection. You can still add text or draw.");
    for (int i = 0; i < count; ++i) {
        if (i % 128 == 0)
            check(stop);
        auto e = inspect(page, i);
        if (e.valid())
            results.push_back(e);
    }
    return results;
}
TextSpec PageEditor::describe(FPDF_PAGE page, const Element& element) {
    if (element.image)
        fail(L"Select a text object.");
    auto obj = selected(page, element);
    TextSpec spec;
    spec.text = objectText(page, obj);
    if (spec.text.empty() || spec.text.find_first_of(L"\r\n") != std::wstring::npos ||
        spec.text.find(L'\0') != std::wstring::npos)
        fail(L"This object does not contain a readable single line of text. You can add new text instead.");
    spec.face = Typeface::Original;
    spec.originalFont = fontName(obj);
    float size{};
    if (!FPDFTextObj_GetFontSize(obj, &size))
        fail(L"Cannot read this text size.");
    spec.points = size * matrixScale(matrixOf(obj));
    unsigned r{}, g{}, b{}, a{};
    if (FPDFPageObj_GetFillColor(obj, &r, &g, &b, &a))
        spec.color = RGB(r, g, b);
    return spec;
}
namespace {
#ifdef _WIN32
struct DeviceFont {
    HDC dc{};
    HFONT font{};
    HGDIOBJ old{};
    explicit DeviceFont(Typeface face) {
        dc = CreateCompatibleDC(nullptr);
        font = CreateFontW(-64, 0, 0, 0, face == Typeface::Bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                           DEFAULT_PITCH,
                           face == Typeface::Serif  ? L"Times New Roman"
                           : face == Typeface::Mono ? L"Courier New"
                                                    : L"Arial");
        if (dc && font)
            old = SelectObject(dc, font);
    }
    DeviceFont(const DeviceFont&) = delete;
    ~DeviceFont() {
        if (old)
            SelectObject(dc, old);
        if (dc)
            DeleteDC(dc);
        if (font)
            DeleteObject(font);
    }
};
#endif
std::string hexCode(unsigned c) {
    char value[5]{};
    snprintf(value, sizeof value, "%04X", c & 0xffff);
    return value;
}
std::wstring unicodeLetters(wchar_t c) {
    // Keep the glyph for the contextual Arabic form, but map it back to
    // the underlying searchable letter(s) in the PDF's ToUnicode table.
    if ((c >= 0xfb50 && c <= 0xfdff) || (c >= 0xfe70 && c <= 0xfefc)) {
#ifdef _WIN32
        wchar_t letters[20]{};
        int n = NormalizeString(NormalizationKC, &c, 1, letters, 20);
#else
        auto normalized = QString::fromWCharArray(&c, 1).normalized(QString::NormalizationForm_KC).toStdWString();
        auto letters = normalized.data();
        int n = int(normalized.size());
#endif
        if (n > 0) {
            // The lam-alef ligature stores both letters in visual order.
            if (c >= 0xfef5 && c <= 0xfefc && n == 2)
                std::swap(letters[0], letters[1]);
            return {letters, size_t(n)};
        }
    }
    return {c};
}
} // namespace
FPDF_FONT PageEditor::systemFont(Typeface face) {
    int slot = int(face) - 1;
    if (slot < 0 || slot >= int(fonts.size()))
        fail(L"Choose a font.");
    if (fonts[slot])
        return fonts[slot];
    DeviceFont font(face);
#ifdef _WIN32
    OUTLINETEXTMETRICW metrics{};
    if (!font.old || !GetOutlineTextMetricsW(font.dc, sizeof metrics, &metrics) ||
        (metrics.otmfsType & (0x2 | 0x4 | 0x100 | 0x200)))
        fail(L"This font cannot be embedded for editing. Choose another font.");
    DWORD length = GetFontData(font.dc, 0, 0, nullptr, 0);
    if (!length || length > 16 * MiB)
        fail(L"Cannot read the selected font.");
    std::vector<uint8_t> data(length);
    if (GetFontData(font.dc, 0, 0, data.data(), length) != length)
        fail(L"Could not read this Windows font.");
#else
    const auto& data = font.bytes;
    auto length = uint32_t(data.size());
#endif
    // Generate a compact code per character, including a distinct ordinary
    // space even in fonts where U+0020 and U+00A0 share a glyph.
    auto& codes = charcodes[slot];
    for (auto& op : changes)
        if (op->kind == EditKind::Text && (op->label.face == face || op->label.face == Typeface::Original))
            for (auto c : visualOrder(op->label.text))
                codes.try_emplace(c);
    std::vector<uint8_t> glyphs{0, 0};
    std::string cmap = "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n"
                       "/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n"
                       "/CMapName /Viewer-UCS def\n/CMapType 2 def\n1 begincodespacerange\n"
                       "<0000> <FFFF>\nendcodespacerange\n";
    std::string block;
    int count = 0;
    auto flush = [&] {
        if (count)
            cmap += std::to_string(count) + " beginbfchar\n" + block + "endbfchar\n";
        block.clear();
        count = 0;
    };
    for (auto& [c, code] : codes) {
#ifdef _WIN32
        WORD glyph{};
        if (GetGlyphIndicesW(font.dc, &c, 1, &glyph, GGI_MARK_NONEXISTING_GLYPHS) != 1 || !glyph ||
            glyph == 0xffff)
            continue;
#else
        auto glyph = font.glyph(c);
        if (!glyph)
            continue;
#endif
        // Subsetting in this PDFium build keeps only the first Unicode
        // scalar of a multi-letter glyph. Preserve its advance and appearance
        // with one visible glyph and zero-width continuations for extraction.
        for (wchar_t letter : unicodeLetters(c)) {
            if (!code.empty()) {
#ifdef _WIN32
                int width{};
                if (GetGlyphIndicesW(font.dc, L"\u200B", 1, &glyph, GGI_MARK_NONEXISTING_GLYPHS) != 1 ||
                    !glyph || glyph == 0xffff || !GetCharWidthI(font.dc, 0, 1, &glyph, &width) || width)
#else
                glyph = font.glyph(L'\u200B', true);
                if (!glyph)
#endif
                    fail(L"This font cannot encode joined letters. Choose another font.");
            }
            if (glyphs.size() / 2 > 65535)
                fail(L"Too many unique characters in this draft.");
            code.push_back(uint32_t(glyphs.size() / 2));
            glyphs.push_back(uint8_t(glyph >> 8));
            glyphs.push_back(uint8_t(glyph));
            block += "<" + hexCode(code.back()) + "> <" + hexCode(letter) + ">\n";
            if (++count == 100)
                flush();
        }
    }
    flush();
    cmap += "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
    fonts[slot] = FPDFText_LoadCidType2Font(doc, data.data(), length, cmap.c_str(), glyphs.data(),
                                            uint32_t(glyphs.size()));
    if (!fonts[slot])
        fail(L"Could not embed the selected font.");
    return fonts[slot];
}
namespace {
std::wstring canonical(std::wstring_view s) {
    if (s.empty())
        return {};
#ifdef _WIN32
    std::wstring value(4 * s.size() + 16, 0);
    int len = NormalizeString(NormalizationKC, s.data(), int(s.size()), value.data(), int(value.size()));
    if (len <= 0)
        fail(L"Could not verify the text of this object.");
    value.resize(len);
#else
    auto value = QString::fromWCharArray(s.data(), s.size()).normalized(QString::NormalizationForm_KC).toStdWString();
#endif
    // PDF text extraction can infer spaces at object boundaries.
    while (!value.empty() && value.back() == L' ')
        value.pop_back();
    value.erase(0, value.find_first_not_of(L' '));
    return value;
}
bool textMatches(FPDF_PAGE page, FPDF_PAGEOBJECT obj, const std::wstring& expected,
                 const std::wstring& visual) {
    auto actual = canonical(objectText(page, obj));
    return !actual.empty() && (actual == canonical(expected) || actual == canonical(visual));
}
void paintText(FPDF_PAGEOBJECT obj, EditColor color, unsigned alpha) {
    if (!FPDFPageObj_SetFillColor(obj, GetRValue(color), GetGValue(color), GetBValue(color), alpha))
        fail(L"Could not apply the text color.");
}
} // namespace
void PageEditor::setText(FPDF_PAGE page, const Edit& edit) {
    const auto& spec = edit.label;
    if (spec.text.empty() || spec.text.size() > maxEditText ||
        std::all_of(spec.text.begin(), spec.text.end(), [](wchar_t c) { return iswspace(c); }) ||
        std::any_of(spec.text.begin(), spec.text.end(), [](wchar_t c) {
            auto code = static_cast<unsigned>(c);
            return code < 32 || code > 0xffff || (code >= 0xd800 && code <= 0xdfff);
        }))
        fail(L"Enter a single line of text without emoji or control characters.");
    if (!(spec.points >= 1 && spec.points <= 1000))
        fail(L"Choose a text size between 1 and 1000 points.");
    auto visual = visualOrder(spec.text);
#ifdef _WIN32
    auto content = reinterpret_cast<FPDF_WIDESTRING>(visual.c_str());
#else
    auto utf16 = QString::fromStdWString(visual);
    auto content = reinterpret_cast<FPDF_WIDESTRING>(utf16.utf16());
#endif
    FS_MATRIX m{};
    float fontSize = spec.points;
    unsigned alpha = 255;
    auto face = spec.face;
    if (edit.target.valid()) {
        if (edit.target.image)
            fail(L"Select a text object to change.");
        auto original = selected(page, edit.target);
        m = matrixOf(original);
        fontSize /= matrixScale(m);
        unsigned r{}, g{}, b{};
        FPDFPageObj_GetFillColor(original, &r, &g, &b, &alpha);
        if (face == Typeface::Original) {
            // Many PDFs embed a subset containing just the used glyphs.
            // SetText may silently skip missing glyphs. Check before accepting.
            if (FPDFTextObj_SetFontSize(original, fontSize) && FPDFText_SetText(original, content)) {
                paintText(original, spec.color, alpha);
                setMatrix(original, m);
                if (textMatches(page, original, spec.text, visual))
                    return;
            }
            auto name = fontName(original);
            face = name.find(L"Bold") != name.npos      ? Typeface::Bold
                   : name.find(L"Times") != name.npos   ? Typeface::Serif
                   : name.find(L"Courier") != name.npos ? Typeface::Mono
                                                        : Typeface::Sans;
        }
        remove(page, original);
    } else {
        auto p = onPage(page, edit.from);
        int turns = (FPDFPage_GetRotation(page) + edit.viewRotation) & 3;
        constexpr float cosines[]{1, 0, -1, 0}, sines[]{0, 1, 0, -1};
        m = {cosines[turns], sines[turns], -sines[turns], cosines[turns], float(p.x), float(p.y)};
    }
    if (face < Typeface::Sans || face > Typeface::Mono)
        fail(L"Choose a font for this text.");
    constexpr const char* standard[] = {"Helvetica", "Helvetica-Bold", "Times-Roman", "Courier"};
    bool ascii = std::all_of(visual.begin(), visual.end(), [](wchar_t c) { return c >= 32 && c < 127; });
    Object text(ascii ? FPDFPageObj_NewTextObj(doc, standard[int(face) - 1], fontSize)
                      : FPDFPageObj_CreateTextObj(doc, systemFont(face), fontSize));
    std::vector<uint32_t> ids;
    if (!ascii) {
        for (wchar_t c : visual) {
            const auto& code = charcodes[int(face) - 1].at(c);
            if (code.empty())
                fail(L"The selected font does not support every character. Choose another font.");
            ids.insert(ids.end(), code.begin(), code.end());
        }
    }
    if (!(ascii ? FPDFText_SetText(text.value, content)
                : FPDFText_SetCharcodes(text.value, ids.data(), ids.size())))
        fail(L"Could not set this text. Try another font.");
    paintText(text.value, spec.color, alpha);
    setMatrix(text.value, m);
    auto added = text.value;
    text.insert(page, edit.target.index);
    if (!textMatches(page, added, spec.text, visual))
        fail(L"The selected font or position could not reproduce all of the text. Try another font or "
             L"location.");
}
void PageEditor::apply(FPDF_PAGE page, const Edit& edit) {
    switch (edit.kind) {
    case EditKind::Text:
        setText(page, edit);
        break;
    case EditKind::Move: {
        auto obj = selected(page, edit.target);
        auto m = matrixOf(obj);
        auto from = onPage(page, edit.from), to = onPage(page, edit.to);
        m.e += float(to.x - from.x);
        m.f += float(to.y - from.y);
        setMatrix(obj, m);
        if (!inspect(page, edit.target.index).valid())
            fail(L"Keep the object on the page.");
        break;
    }
    case EditKind::Remove:
        remove(page, selected(page, edit.target));
        break;
    case EditKind::Highlight: {
        auto a = onPage(page, edit.from), b = onPage(page, edit.to);
        double w = std::abs(a.x - b.x), h = std::abs(a.y - b.y);
        if (w < .1 || h < .1)
            fail(L"Drag a rectangle to highlight an area.");
        Object rect(FPDFPageObj_CreateNewRect(float(std::min(a.x, b.x)), float(std::min(a.y, b.y)), float(w),
                                              float(h)));
        FPDFPageObj_SetBlendMode(rect.value, "Multiply");
        if (!FPDFPath_SetDrawMode(rect.value, FPDF_FILLMODE_WINDING, 0) ||
            !FPDFPageObj_SetFillColor(rect.value, GetRValue(edit.color), GetGValue(edit.color),
                                      GetBValue(edit.color), 120))
            fail(L"Could not add this highlight.");
        rect.insert(page);
        break;
    }
    case EditKind::Ink: {
        if (edit.stroke.size() < 2 || edit.stroke.size() > maxStroke ||
            !(edit.thickness >= .25f && edit.thickness <= 48.f))
            fail(L"Draw a shorter pen stroke.");
        auto first = onPage(page, edit.stroke.front());
        Object path(FPDFPageObj_CreateNewPath(float(first.x), float(first.y)));
        for (size_t i = 1; i < edit.stroke.size(); ++i) {
            auto pt = onPage(page, edit.stroke[i]);
            if (!FPDFPath_LineTo(path.value, float(pt.x), float(pt.y)))
                fail(L"Could not draw this line.");
        }
        if (!FPDFPath_SetDrawMode(path.value, FPDF_FILLMODE_NONE, 1) ||
            !FPDFPageObj_SetLineCap(path.value, FPDF_LINECAP_ROUND) ||
            !FPDFPageObj_SetLineJoin(path.value, FPDF_LINEJOIN_ROUND) ||
            !FPDFPageObj_SetStrokeWidth(path.value, edit.thickness) ||
            !FPDFPageObj_SetStrokeColor(path.value, GetRValue(edit.color), GetGValue(edit.color),
                                        GetBValue(edit.color), 255))
            fail(L"Could not set the pen style.");
        path.insert(page);
        break;
    }
    default:
        fail(L"Unknown page edit.");
    }
}
} // namespace pdf
