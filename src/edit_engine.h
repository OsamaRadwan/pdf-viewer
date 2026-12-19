#pragma once
#include "edits.h"
#include <fpdf_edit.h>
#include <array>
#include <map>

namespace pdf {
// PDFium may return Arabic words in visual order when an independent
// left-to-right label is on the same baseline. Keep box indices with letters.
std::vector<int> rtlOrder(FPDF_TEXTPAGE text, int first, int count);
class PageEditor {
    FPDF_DOCUMENT doc;
    const Revision& changes;
    std::array<std::map<wchar_t, std::vector<uint32_t>>, 4> charcodes;
    std::array<FPDF_FONT, 4> fonts{};
    FPDF_FONT windowsFont(Typeface face);
    void setText(FPDF_PAGE page, const Edit& edit);

  public:
    PageEditor(FPDF_DOCUMENT doc, const Revision& changes) : doc(doc), changes(changes) {}
    ~PageEditor();
    PageEditor(const PageEditor&) = delete;
    static std::vector<Element> elements(FPDF_PAGE page, const Cancel& stop);
    static TextSpec describe(FPDF_PAGE page, const Element& element);
    void apply(FPDF_PAGE page, const Edit& edit);
};
} // namespace pdf
