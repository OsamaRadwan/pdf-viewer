#include "font.h"
#include "storage.h"
#include <fontconfig/fontconfig.h>
#include <fribidi.h>
#include <QFile>

namespace pdf {
std::wstring visualLine(std::wstring_view input) {
    std::vector<FriBidiChar> line(input.begin(), input.end()), visual(line.size());
    FriBidiParType direction = FRIBIDI_PAR_ON;
    if (!fribidi_log2vis(line.data(), int(line.size()), &direction, visual.data(), nullptr, nullptr, nullptr))
        fail(L"Could not arrange this line of text.");
    std::wstring output;
    output.reserve(visual.size());
    for (auto ch : visual) {
        // FriBidi writes a filler in the slot consumed by a lam-alef ligature.
        if (ch != FRIBIDI_CHAR_FILL)
            output += wchar_t(ch);
    }
    return output;
}

DeviceFont::DeviceFont(Typeface type) {
    auto family = type == Typeface::Mono    ? "DejaVu Sans Mono"
                  : type == Typeface::Serif ? "DejaVu Serif"
                                            : "DejaVu Sans";
    using Pattern = std::unique_ptr<FcPattern, decltype(&FcPatternDestroy)>;
    Pattern requested(FcPatternCreate(), FcPatternDestroy);
    if (!requested)
        fail(L"Could not initialize Fontconfig.");
    FcPatternAddString(requested.get(), FC_FAMILY, reinterpret_cast<const FcChar8*>(family));
    FcPatternAddInteger(requested.get(), FC_WEIGHT,
                        type == Typeface::Bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
    FcPatternAddBool(requested.get(), FC_SCALABLE, FcTrue);
    FcConfigSubstitute(nullptr, requested.get(), FcMatchPattern);
    FcDefaultSubstitute(requested.get());
    FcResult result{};
    Pattern found(FcFontMatch(nullptr, requested.get(), &result), FcPatternDestroy);
    FcChar8* path{};
    if (!found || FcPatternGetString(found.get(), FC_FILE, 0, &path) != FcResultMatch)
        fail(L"Install DejaVu fonts or choose another font.");
    QFile file(QFile::decodeName(reinterpret_cast<const char*>(path)));
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > qint64(16 * MiB))
        fail(L"Cannot read the selected font.");
    bytes.resize(size_t(file.size()));
    if (file.read(reinterpret_cast<char*>(bytes.data()), qint64(bytes.size())) != qint64(bytes.size()))
        fail(L"Cannot read the selected font.");
    if (FT_Init_FreeType(&library))
        fail(L"Cannot initialize FreeType.");
    if (FT_New_Memory_Face(library, bytes.data(), FT_Long(bytes.size()), 0, &face) || !FT_IS_SFNT(face) ||
        face->num_faces != 1 ||
        (FT_Get_FSType_Flags(face) &
         (FT_FSTYPE_RESTRICTED_LICENSE_EMBEDDING | FT_FSTYPE_PREVIEW_AND_PRINT_EMBEDDING |
          FT_FSTYPE_NO_SUBSETTING | FT_FSTYPE_BITMAP_EMBEDDING_ONLY))) {
        if (face)
            FT_Done_Face(face);
        FT_Done_FreeType(library);
        fail(L"This font cannot be embedded for editing. Choose another font.");
    }
}
DeviceFont::~DeviceFont() {
    FT_Done_Face(face);
    FT_Done_FreeType(library);
}
uint16_t DeviceFont::glyph(wchar_t letter, bool requireZeroWidth) const {
    auto index = FT_Get_Char_Index(face, FT_ULong(letter));
    if (!index || index >= 0xffff)
        return 0;
    if (requireZeroWidth &&
        (FT_Load_Glyph(face, index, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING) || face->glyph->advance.x != 0))
        return 0;
    return uint16_t(index);
}
} // namespace pdf
