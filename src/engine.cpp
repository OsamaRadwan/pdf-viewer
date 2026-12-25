#include "engine.h"
#include <fpdfview.h>
#include <fpdf_doc.h>
#include <fpdf_text.h>
#include <fpdf_formfill.h>
#include <fpdf_progressive.h>
#include <fpdf_signature.h>
#include <fpdf_save.h>
#include "edit_engine.h"
#include <chrono>
#include <unordered_set>
#include <set>
#include <exception>
#include <cwctype>
#include <cassert>
#ifndef _WIN32
#include <cstring>
#include <QString>
#endif

namespace pdf {
using Clock = std::chrono::steady_clock;
Library::Library() {
    FPDF_LIBRARY_CONFIG config{};
    config.version = 2;
    FPDF_InitLibraryWithConfig(&config);
}
Library::~Library() {
    FPDF_DestroyLibrary();
}
void Password::clear() noexcept {
#ifdef _WIN32
    SecureZeroMemory(wide.data(), sizeof(wide));
    SecureZeroMemory(utf8.data(), sizeof(utf8));
#else
    explicit_bzero(wide.data(), sizeof(wide));
    explicit_bzero(utf8.data(), sizeof(utf8));
#endif
}
namespace {
constexpr int extent = 1'000'000;
struct Pause : IFSDK_PAUSE {
    const Cancel& stop;
    Clock::time_point until;
    explicit Pause(const Cancel& stop) : IFSDK_PAUSE{}, stop(stop) {
        version = 1;
        NeedToPauseNow = [](IFSDK_PAUSE* self) -> int {
            auto& p = *static_cast<Pause*>(self);
            return (p.stop && p.stop()) || Clock::now() >= p.until;
        };
    }
    void slice() { until = Clock::now() + std::chrono::milliseconds(14); }
};
struct Forms : FPDF_FORMFILLINFO {
    FPDF_PAGE current{};
    int index = -1;
    Forms() : FPDF_FORMFILLINFO{} {
        version = 1;
        FFI_GetPage = [](FPDF_FORMFILLINFO* p, FPDF_DOCUMENT, int i) -> FPDF_PAGE {
            auto f = static_cast<Forms*>(p);
            return i == f->index ? f->current : nullptr;
        };
        FFI_GetCurrentPage = [](FPDF_FORMFILLINFO* p, FPDF_DOCUMENT) {
            return static_cast<Forms*>(p)->current;
        };
        FFI_GetRotation = [](FPDF_FORMFILLINFO*, FPDF_PAGE) { return 0; };
        FFI_Invalidate = [](FPDF_FORMFILLINFO*, FPDF_PAGE, double, double, double, double) {};
        FFI_SetCursor = [](FPDF_FORMFILLINFO*, int) {};
        FFI_SetTimer = [](FPDF_FORMFILLINFO*, int, TimerCallback) { return 0; };
        FFI_KillTimer = [](FPDF_FORMFILLINFO*, int) {};
        FFI_OnChange = [](FPDF_FORMFILLINFO*) {};
        FFI_ExecuteNamedAction = [](FPDF_FORMFILLINFO*, FPDF_BYTESTRING) {};
        // No JS platform, URI/navigation callbacks, focus or input events.
    }
};
template <class Getter> std::wstring readWide(Getter get, unsigned maxBytes) {
    unsigned long n = get(nullptr, 0);
    if (n < 2 || n > maxBytes || (n & 1))
        return {};
#ifdef _WIN32
    std::wstring s(n / 2, 0);
    if (get(s.data(), n) != n)
        return {};
#else
    // PDFium always returns UTF-16. Linux wchar_t stores a full scalar.
    std::u16string raw(n / 2, 0);
    if (get(raw.data(), n) != n)
        return {};
    auto s = QString::fromStdU16String(raw).toStdWString();
#endif
    while (!s.empty() && !s.back())
        s.pop_back();
    for (auto& c : s)
        if (c < L' ' || (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069))
            c = L' ';
    return s;
}
std::wstring webLink(FPDF_DOCUMENT doc, FPDF_ACTION action) {
    unsigned long n = FPDFAction_GetURIPath(doc, action, nullptr, 0);
    if (n < 2 || n > 2049)
        return {};
    std::string bytes(n, 0);
    if (FPDFAction_GetURIPath(doc, action, bytes.data(), n) != n || bytes.find('\0') != n - 1)
        return {};
#ifdef _WIN32
    std::wstring value(n, 0);
    int length =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), int(n - 1), value.data(), int(n));
    if (!length)
        return {};
    value.resize(length);
#else
    auto decoded = QString::fromUtf8(bytes.data(), n - 1);
    if (decoded.contains(QChar::ReplacementCharacter))
        return {};
    auto value = decoded.toStdWString();
#endif
    return validWebAddress(value) ? value : std::wstring{};
}
[[noreturn]] void textLimit() {
    fail(L"This page needs more than the 16 MiB text allowance. Its text cannot be read in full.");
}
} // namespace

struct Document::Impl {
    DocumentInfo meta;
    FPDF_FILEACCESS access{};
    FPDF_DOCUMENT doc{};
    Forms forms;
    FPDF_FORMHANDLE form{};
    FPDF_TEXTPAGE text{};
    // Addresses in the outline are ordinal paths, never long-lived PDFium
    // pointers. They survive a reader refresh, and the path length is bounded.
    struct Node {
        int parent{}, ordinal{}, depth{};
    };
    std::vector<Node> nodes{{}};
    uint64_t bytesRead{};
    bool canRefresh{};
    std::set<int> changedPages;
    static int readBlock(void* user, unsigned long pos, unsigned char* out, unsigned long count) {
        auto& self = *static_cast<Impl*>(user);
        if (!self.meta.source->read(pos, out, count))
            return 0;
        self.bytesRead += count;
        return 1;
    }
    ~Impl() {
        closePage();
        if (form)
            FPDFDOC_ExitFormFillEnvironment(form);
        if (doc)
            FPDF_CloseDocument(doc);
    }
    void closePage() {
        if (text) {
            FPDFText_ClosePage(text);
            text = nullptr;
        }
        if (forms.current) {
            if (form)
                FORM_OnBeforeClosePage(forms.current, form);
            FPDF_ClosePage(forms.current);
            forms.current = nullptr;
            forms.index = -1;
        }
    }
    void refreshReader() {
        // PDFium can retain image streams after FPDF_ClosePage. On large,
        // unencrypted, form-free documents, discard that parser state between
        // pages after 64 MiB of input. Reads are a trigger, not a memory bound.
        // Both readers use exactly the same live source, even after a rename.
        if (!canRefresh || bytesRead < 64 * MiB)
            return;
        auto fresh = FPDF_LoadCustomDocument(&access, nullptr);
        if (fresh && FPDF_GetPageCount(fresh) == meta.pages && FPDF_GetFormType(fresh) == FORMTYPE_NONE &&
            FPDF_GetDocPermissions(fresh) == FPDF_GetDocPermissions(doc)) {
            FPDF_CloseDocument(doc);
            doc = fresh;
        } else {
            if (fresh)
                FPDF_CloseDocument(fresh);
            canRefresh = false;
        }
        bytesRead = 0;
    }
    FPDF_PAGE page(int i) {
        if (i < 0 || i >= meta.pages)
            fail(L"Page is outside the document.");
        if (forms.index == i && forms.current)
            return forms.current;
        closePage();
        refreshReader();
        forms.current = FPDF_LoadPage(doc, i);
        if (!forms.current)
            fail(L"Page " + std::to_wstring(i + 1) + L" could not be read.");
        forms.index = i;
        if (form)
            FORM_OnAfterLoadPage(forms.current, form);
        return forms.current;
    }
    FPDF_TEXTPAGE textPage(int i) {
        auto native = page(i);
        if (!text)
            text = FPDFText_LoadPage(native);
        if (!text)
            fail(L"Unable to read the text layer on this page.");
        return text;
    }
    Point point(double x, double y) const {
        int u{}, v{};
        if (!std::isfinite(x) || !std::isfinite(y) ||
            !FPDF_PageToDevice(forms.current, 0, 0, extent, extent, 0, x, y, &u, &v))
            return {};
        return {std::clamp(u / double(extent), -1., 2.), std::clamp(v / double(extent), -1., 2.)};
    }
    Box box(double left, double top, double right, double bottom) const {
        auto a = point(left, top), b = point(right, bottom);
        return {float(std::min(a.x, b.x)), float(std::min(a.y, b.y)), float(std::max(a.x, b.x)),
                float(std::max(a.y, b.y))};
    }
    Destination destination(FPDF_DEST d, FPDF_ACTION action, bool web) const {
        if (action) {
            auto type = FPDFAction_GetType(action);
            if (web && type == PDFACTION_URI) {
                Destination out;
                out.url = webLink(doc, action);
                return out;
            }
            if (type != PDFACTION_GOTO)
                return {};
            d = FPDFAction_GetDest(doc, action);
        }
        if (!d)
            return {};
        int i = FPDFDest_GetDestPageIndex(doc, d);
        if (i < 0 || i >= meta.pages)
            return {};
        Destination dest{i};
        int hasX{}, hasY{}, hasZoom{};
        float x{}, y{}, zoom{};
        if (FPDFDest_GetLocationInPage(d, &hasX, &hasY, &hasZoom, &x, &y, &zoom)) {
            if (hasX && std::isfinite(x))
                dest.x = x;
            if (hasY && std::isfinite(y))
                dest.y = y;
        } else {
            unsigned long n{};
            float v[4]{};
            auto mode = FPDFDest_GetView(d, &n, v);
            if (n && std::isfinite(v[0])) {
                if (mode == PDFDEST_VIEW_FITH || mode == PDFDEST_VIEW_FITBH)
                    dest.y = v[0];
                if (mode == PDFDEST_VIEW_FITV || mode == PDFDEST_VIEW_FITBV)
                    dest.x = v[0];
                if (mode == PDFDEST_VIEW_FITR && n >= 4 && std::isfinite(v[3])) {
                    dest.x = v[0];
                    dest.y = v[3];
                }
            }
        }
        return dest;
    }
};

Document::Document(const std::wstring& path, Password* password)
    : Document(std::make_shared<Source>(path), password) {
}
Document::Document(std::shared_ptr<const Source> source, Password* password)
    : impl(std::make_unique<Impl>()) {
    auto& p = *impl;
    p.meta.source = source;
    p.access.m_FileLen = static_cast<unsigned long>(source->size());
    p.access.m_GetBlock = Impl::readBlock;
    p.access.m_Param = &p;
#ifdef _WIN32
    if (password && !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, password->wide.data(), -1,
                                         password->utf8.data(), int(password->utf8.size()), nullptr, nullptr))
        fail(L"Could not read the password.");
#else
    if (password) {
        auto length = std::find(password->wide.begin(), password->wide.end(), L'\0') - password->wide.begin();
        auto encoded = QString::fromWCharArray(password->wide.data(), length).toUtf8();
        bool valid = size_t(encoded.size()) < password->utf8.size();
        if (valid)
            std::memcpy(password->utf8.data(), encoded.constData(), encoded.size() + 1);
        explicit_bzero(encoded.data(), encoded.size());
        if (!valid)
            fail(L"Could not read the password.");
    }
#endif
    p.doc = FPDF_LoadCustomDocument(&p.access, password ? password->utf8.data() : nullptr);
    if (password)
        password->clear();
    if (!p.doc) {
        switch (FPDF_GetLastError()) {
        case FPDF_ERR_PASSWORD:
            throw PasswordNeeded{};
        case FPDF_ERR_SECURITY:
            fail(L"This PDF uses an unsupported security method.");
        case FPDF_ERR_FILE:
#ifdef _WIN32
            fail(L"Windows could not read the file.");
#else
            fail(L"Could not read the file.");
#endif
        case FPDF_ERR_FORMAT:
            fail(L"This file is not a readable PDF. It may be incomplete or damaged.");
        default:
            fail(L"PDFium could not open this document.");
        }
    }
    auto formType = FPDF_GetFormType(p.doc);
    if (formType == FORMTYPE_XFA_FULL || formType == FORMTYPE_XFA_FOREGROUND)
        fail(L"This document uses XFA forms, which this viewer cannot display faithfully.");
    p.meta.pages = FPDF_GetPageCount(p.doc);
    if (p.meta.pages <= 0)
        fail(L"This PDF has no readable pages.");
    if (p.meta.pages > maxPages)
        fail(L"This document exceeds the page limit.");
    auto bits = FPDF_GetDocPermissions(p.doc);
    p.meta.canCopy = (bits & 16u) != 0;
    p.meta.canPrint = (bits & 4u) != 0;
    p.meta.lowResolution = p.meta.canPrint && FPDF_GetSecurityHandlerRevision(p.doc) >= 3 && !(bits & 2048u);
    p.meta.hasForms = formType == FORMTYPE_ACRO_FORM;
    p.meta.canEdit =
        (bits & 8u) && FPDF_GetSecurityHandlerRevision(p.doc) < 0 && FPDF_GetSignatureCount(p.doc) == 0;
    p.canRefresh = !password && formType == FORMTYPE_NONE && source->size() > 64 * MiB &&
                   FPDF_GetSecurityHandlerRevision(p.doc) < 0;
    p.bytesRead = 0;
    if (p.meta.hasForms) {
        p.form = FPDFDOC_InitFormFillEnvironment(p.doc, &p.forms);
        if (!p.form)
            fail(L"Form appearances could not be initialized.");
        FPDF_RemoveFormFieldHighlight(p.form);
    }
}
Document::~Document() = default;
const DocumentInfo& Document::info() const {
    return impl->meta;
}
namespace {
void requireEditable(const DocumentInfo& info) {
    if (!info.canEdit)
        fail(L"Signed or protected PDFs can be viewed but cannot be edited.");
}
struct PdfWriter : FPDF_FILEWRITE {
    const pdf::WriteBlock& write;
    std::exception_ptr error;
    explicit PdfWriter(const pdf::WriteBlock& block) : FPDF_FILEWRITE{}, write(block) {
        version = 1;
        WriteBlock = [](FPDF_FILEWRITE* output, const void* bytes, unsigned long n) -> int {
            auto& self = *static_cast<PdfWriter*>(output);
            if (self.error)
                return 0;
            try {
                self.write(bytes, n);
                return 1;
            } catch (...) {
                // Exceptions must never unwind across the PDFium callback.
                self.error = std::current_exception();
                return 0;
            }
        };
    }
};
} // namespace
std::vector<Element> Document::elements(int page, const Cancel& stop) {
    requireEditable(info());
    return PageEditor::elements(impl->page(page), stop);
}
TextSpec Document::describe(int page, const Element& element) {
    requireEditable(info());
    return PageEditor::describe(impl->page(page), element);
}
std::unique_ptr<Document> Document::revised(const Revision& changes, const Cancel& stop) const {
    requireEditable(info());
    if (changes.size() > maxEdits)
        fail(L"Save and reopen the edited PDF before making more changes.");
    check(stop);
    // Build a candidate from the exact open file handle. Neither an interrupted
    // operation nor a failed PDFium update can damage the visible revision.
    auto next = std::unique_ptr<Document>(new Document(info().source, nullptr));
    auto& p = *next->impl;
    requireEditable(p.meta);
    if (changes.empty())
        return next;
    p.canRefresh = false;
    PageEditor editor(p.doc, changes);
    for (size_t i = 0; i < changes.size(); ++i) {
        check(stop);
        const auto& edit = *changes[i];
        auto page = p.page(edit.page);
        if (edit.kind == EditKind::DeletePage) {
            if (p.meta.pages <= 1)
                fail(L"A PDF must keep at least one page.");
            p.closePage();
            FPDFPage_Delete(p.doc, edit.page);
            if (FPDF_GetPageCount(p.doc) != p.meta.pages - 1)
                fail(L"Could not remove this page.");
            --p.meta.pages;
            std::set<int> shifted;
            for (int n : p.changedPages)
                if (n != edit.page)
                    shifted.insert(n > edit.page ? n - 1 : n);
            shifted.insert(std::min(edit.page, p.meta.pages - 1));
            p.changedPages = std::move(shifted);
            continue;
        }
        p.changedPages.insert(edit.page);
        if (edit.kind == EditKind::Rotate) {
            int old = FPDFPage_GetRotation(page);
            if (old < 0)
                fail(L"This page has an invalid rotation.");
            int turns = (old + 1) % 4;
            FPDFPage_SetRotation(page, turns);
            if (FPDFPage_GetRotation(page) != turns)
                fail(L"Could not rotate this page.");
        } else {
            editor.apply(page, edit);
            // Consecutive drawing strokes only append content. Serialize once
            // per run. Reload before using object indices from a later preview.
            if (i + 1 < changes.size() && changes[i + 1]->page == edit.page &&
                (changes[i + 1]->kind == EditKind::Ink || changes[i + 1]->kind == EditKind::Highlight))
                continue;
            if (!FPDFPage_GenerateContent(page))
                fail(L"Could not write the edited page.");
        }
        p.closePage();
    }
    check(stop);
    return next;
}
void Document::saveEdited(const std::wstring& path, bool replace, const Cancel& stop) {
    requireEditable(info());
    auto& p = *impl;
    p.closePage();
    writePdf(
        *p.meta.source, path, replace, stop,
        [&](const WriteBlock& write) {
            PdfWriter writer(write);
            bool ok = FPDF_SaveAsCopy(p.doc, &writer, FPDF_NO_INCREMENTAL | FPDF_SUBSET_NEW_FONTS);
            if (writer.error)
                std::rethrow_exception(writer.error);
            if (!ok)
                fail(L"PDFium could not save the edited document.");
        },
        [&](const std::wstring& temp) {
            Document saved(temp);
            if (saved.info().pages != info().pages)
                fail(L"The saved copy has an unexpected page count.");
            for (int page : p.changedPages) {
                check(stop);
                auto expected = size(page), actual = saved.size(page);
                if (std::abs(expected.w - actual.w) > .01 || std::abs(expected.h - actual.h) > .01)
                    fail(L"The saved copy has unexpected page dimensions.");
                // Font subsetting and character maps can change at serialization
                // time even when the rendered page looks right. Compare the text
                // streams directly, keeping only one page per reader open.
                auto before = p.textPage(page), after = saved.impl->textPage(page);
                int n = FPDFText_CountChars(before);
                if (n < 0 || n != FPDFText_CountChars(after))
                    fail(L"The saved copy changed the text on page " + std::to_wstring(page + 1) + L".");
                for (int i = 0; i < n; ++i) {
                    if (!(i % 512))
                        check(stop);
                    if (FPDFText_GetUnicode(before, i) != FPDFText_GetUnicode(after, i))
                        fail(L"The saved copy changed the text on page " + std::to_wstring(page + 1) + L".");
                }
                saved.render(previewTile(0, page, actual, 0, 192, 192, Purpose::Thumbnail), stop);
            }
        });
}
Size Document::size(int page) {
    FS_SIZEF s{};
    if (page < 0 || page >= info().pages || !FPDF_GetPageSizeByIndexF(impl->doc, page, &s) ||
        !Size{s.width, s.height}.valid())
        fail(L"This page has invalid or unsupported dimensions.");
    return {s.width, s.height};
}
Tile previewTile(Id id, int page, Size size, int rotation, int maxW, int maxH, Purpose purpose) {
    size = size.turned(rotation);
    auto scale = std::min(maxW / size.w, maxH / size.h);
    int w = std::max(1, int(std::round(size.w * scale)));
    int h = std::max(1, int(std::round(size.h * scale)));
    return {id, page, w, h, rotation, {0, 0, w, h}, purpose};
}
std::unique_ptr<Raster> Document::render(Tile tile, const Cancel& stop) {
    check(stop);
    if (tile.use == Purpose::Print && !info().canPrint)
        fail(L"Printing is restricted by this PDF.");
    if (tile.use == Purpose::Print && info().lowResolution) {
        Size points = size(tile.page);
        if (tile.width > std::ceil(points.w * 150 / 72) || tile.height > std::ceil(points.h * 150 / 72))
            fail(L"This PDF permits low-resolution printing only.");
    }
    auto page = impl->page(tile.page);
    auto raster = Raster::make(tile);
    if (!raster)
        fail(L"The page region could not be allocated. Try a smaller view.");
    auto c = tile.clip;
    auto bitmap = FPDFBitmap_CreateEx(c.w, c.h, FPDFBitmap_BGRA, raster->pixels.get(), c.w * 4);
    if (!bitmap)
        fail(L"PDFium could not prepare this page region.");
    struct BitmapGuard {
        FPDF_BITMAP b;
        ~BitmapGuard() { FPDFBitmap_Destroy(b); }
    } bg{bitmap};
    const int flags =
        FPDF_ANNOT | FPDF_RENDER_LIMITEDIMAGECACHE | (tile.use == Purpose::Print ? FPDF_PRINTING : 0);
    Pause pause(stop);
    {
        check(stop);
        pause.slice();
        int status = FPDF_RenderPageBitmap_Start(bitmap, page, -c.x, -c.y, tile.width, tile.height,
                                                 tile.rotation, flags, &pause);
        struct Progressive {
            FPDF_PAGE page;
            ~Progressive() { FPDF_RenderPage_Close(page); }
        } progress{page};
        while (status == FPDF_RENDER_TOBECONTINUED) {
            check(stop);
            pause.slice();
            status = FPDF_RenderPage_Continue(page, &pause);
        }
        if (status != FPDF_RENDER_DONE)
            fail(L"PDFium could not render this page.");
    }
    check(stop);
    if (impl->form)
        FPDF_FFLDraw(impl->form, bitmap, page, -c.x, -c.y, tile.width, tile.height, tile.rotation, flags);
    check(stop);
    return raster;
}

std::unique_ptr<PageText> Document::readText(int page, bool geometry, bool search, const Cancel& stop) {
    if (!search && !info().canCopy)
        fail(L"Text extraction and copying are restricted by this PDF.");
    auto& p = *impl;
    p.textPage(page);
    int count = FPDFText_CountChars(p.text);
    if (count < 0)
        fail(L"Unable to measure the text layer on this page.");
    auto result = std::make_unique<PageText>();
    result->page = page;
    // Reserve worst-case surrogate pairs before allocating. Dialog/clipboard
    // copies obtain separate reservations while this data is still alive.
    const size_t units = size_t(count) * 2;
    size_t cost = 128 + units * (sizeof(wchar_t) + (geometry ? sizeof(Box) : 0) + (search ? sizeof(int) : 0));
    if (!result->bytes.acquire(textBytes, cost))
        textLimit();
    result->value.reserve(units);
    if (geometry)
        result->boxes.reserve(units);
    if (search)
        result->indices.reserve(units);
    int start = 0;
    std::vector<int> order;
    for (int pos = 0; pos < count; ++pos) {
        if (!(pos % 256))
            check(stop);
        unsigned u = FPDFText_GetUnicode(p.text, pos);
        if (size_t(pos - start) >= order.size()) {
            order.clear();
            if (u >= 0x590 && u <= 0x8ff) {
                order = rtlOrder(p.text, pos, count);
                start = pos;
            }
        }
        int i = order.empty() ? pos : order[pos - start];
        if (i != pos)
            u = FPDFText_GetUnicode(p.text, i);
        if (!u || u > 0x10ffff)
            continue;
        Box rect{};
        if (geometry) {
            double l{}, r{}, t{}, b{};
            if (FPDFText_GetCharBox(p.text, i, &l, &r, &b, &t))
                rect = p.box(l, t, r, b);
        }
        auto append = [&](wchar_t c) {
            result->value.push_back(c);
            if (geometry)
                result->boxes.push_back(rect);
            if (search)
                result->indices.push_back(i);
        };
        if (sizeof(wchar_t) == 2 && u > 0xffff) {
            u -= 0x10000;
            append(wchar_t(0xd800 + (u >> 10)));
            append(wchar_t(0xdc00 + (u & 1023)));
        } else
            append(wchar_t(u));
    }
    return result;
}
std::unique_ptr<PageText> Document::text(int page, bool geometry, const Cancel& stop) {
    return readText(page, geometry, false, stop);
}
int PageText::nearest(Point uv, int width, int height, double tolerance) const {
    int found = -1;
    double best = tolerance * tolerance;
    for (size_t i = 0; i < boxes.size(); ++i) {
        auto r = boxes[i];
        if (r.left >= r.right || r.top >= r.bottom)
            continue;
        double dx = (std::clamp(uv.x, double(r.left), double(r.right)) - uv.x) * width;
        double dy = (std::clamp(uv.y, double(r.top), double(r.bottom)) - uv.y) * height;
        double d = dx * dx + dy * dy;
        if (d < best) {
            best = d;
            found = int(i);
        }
        if (d == 0)
            break;
    }
    return found;
}
std::unique_ptr<Match> Document::find(const FindRequest& req, const Cancel& stop) {
    if (req.query.empty() || req.query.size() > 1024)
        fail(L"Use a search phrase of 1 to 1,024 characters.");
    auto data = readText(req.page, false, true, stop);
    int n = int(data->value.size()), lo = 0, hi = n;
    if (req.offset >= 0)
        (req.backwards ? hi : lo) = std::min(n, req.offset);
    if (req.boundary >= 0)
        (req.backwards ? lo : hi) = std::min(n, req.boundary);
    if (hi - lo < int(req.query.size()))
        return {};
    check(stop);
    // An ordinal search uses the engine's Unicode order and literal whitespace.
#ifdef _WIN32
    int at = FindStringOrdinal(req.backwards ? FIND_FROMEND : FIND_FROMSTART, data->value.data() + lo,
                               hi - lo, req.query.data(), int(req.query.size()), !req.exactCase);
    if (at < 0)
        return {};
#else
    std::wstring_view span(data->value.data() + lo, hi - lo), needle(req.query);
    std::wstring folded, query;
    // Simple per-scalar folding keeps engine character indices and selection boxes aligned.
    if (!req.exactCase) {
        auto lower = [](wchar_t ch) { return wchar_t(QChar::toCaseFolded(char32_t(ch))); };
        folded.assign(span);
        query.assign(needle);
        std::transform(folded.begin(), folded.end(), folded.begin(), lower);
        std::transform(query.begin(), query.end(), query.begin(), lower);
        span = folded;
        needle = query;
    }
    auto found = req.backwards ? span.rfind(needle) : span.find(needle);
    if (found == std::wstring_view::npos)
        return {};
    int at = int(found);
#endif
    int first = lo + at, end = first + int(req.query.size());
    auto result = std::make_unique<Match>();
    result->page = req.page;
    result->first = first;
    result->after = end;
    auto range = std::minmax_element(data->indices.begin() + first, data->indices.begin() + end);
    int offset = *range.first, count = *range.second - offset + 1;
    int rects = FPDFText_CountRects(impl->text, offset, count);
    size_t copied = info().canCopy ? (req.query.size() + 1) * sizeof(wchar_t) : 0;
    if (rects < 0 || rects > 8192 || !result->bytes.acquire(textBytes, 128 + copied + rects * sizeof(Box)))
        textLimit();
    if (info().canCopy)
        result->original.assign(data->value.data() + first, req.query.size());
    result->boxes.reserve(rects);
    for (int i = 0; i < rects; ++i) {
        double l{}, r{}, t{}, b{};
        if (FPDFText_GetRect(impl->text, i, &l, &t, &r, &b))
            result->boxes.push_back(impl->box(l, t, r, b));
    }
    return result;
}
std::vector<Link> Document::links(int i) {
    auto page = impl->page(i);
    int start = 0;
    FPDF_LINK link{};
    std::vector<Link> result;
    for (int count = 0; count < 512 && FPDFLink_Enumerate(page, &start, &link); ++count) {
        FS_RECTF r{};
        if (!link || !FPDFLink_GetAnnotRect(link, &r))
            continue;
        auto dest = impl->destination(FPDFLink_GetDest(impl->doc, link), FPDFLink_GetAction(link), true);
        result.push_back({impl->box(r.left, r.top, r.right, r.bottom), std::move(dest)});
    }
    return result;
}
std::vector<Bookmark> Document::children(int parent) {
    auto& p = *impl;
    std::vector<Bookmark> result;
    if (parent < 0 || size_t(parent) >= p.nodes.size())
        return result;
    auto node = p.nodes[parent];
    if (node.depth >= 32)
        return result;
    std::array<int, 32> path{};
    for (int id = parent; id; id = p.nodes[id].parent)
        path[p.nodes[id].depth - 1] = p.nodes[id].ordinal;
    std::unordered_set<FPDF_BOOKMARK> visited;
    FPDF_BOOKMARK branch{};
    for (int level = 0; level < node.depth; ++level) {
        branch = FPDFBookmark_GetFirstChild(p.doc, branch);
        for (int step = 0; branch && step < path[level]; ++step)
            branch = FPDFBookmark_GetNextSibling(p.doc, branch);
        if (!branch || !visited.insert(branch).second)
            return {};
    }
    auto current = FPDFBookmark_GetFirstChild(p.doc, branch);
    for (int n = 0; current && n < 512 && p.nodes.size() < 4097; ++n) {
        if (!visited.insert(current).second)
            break;
        auto title = readWide(
            [&](void* buf, unsigned long length) { return FPDFBookmark_GetTitle(current, buf, length); },
            2048);
        auto dest =
            p.destination(FPDFBookmark_GetDest(p.doc, current), FPDFBookmark_GetAction(current), false);
        bool child = node.depth < 31 && FPDFBookmark_GetFirstChild(p.doc, current);
        int id = int(p.nodes.size());
        result.push_back(
            {id, title.empty() ? L"Untitled bookmark" : std::move(title), child, std::move(dest)});
        p.nodes.push_back({parent, n, node.depth + 1});
        current = FPDFBookmark_GetNextSibling(p.doc, current);
    }
    return result;
}
Position Document::resolve(const Destination& dest) {
    auto native = impl->page(dest.page);
    double x{}, y{};
    if (!FPDF_DeviceToPage(native, 0, 0, extent, extent, 0, 0, 0, &x, &y))
        return {dest.page, {}};
    auto p = impl->point(dest.x.value_or(x), dest.y.value_or(y));
    return {dest.page, {std::clamp(p.x, 0., 1.), std::clamp(p.y, 0., 1.)}};
}
Properties Document::properties() const {
    auto meta = [&](const char* key) {
        return readWide(
            [&](void* buf, unsigned long bytes) { return FPDF_GetMetaText(impl->doc, key, buf, bytes); },
            8192);
    };
    return {meta("Title"), meta("Author")};
}
} // namespace pdf
