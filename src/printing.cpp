#include "printing.h"

namespace pdf {
BITMAPINFO bitmapInfo(const Raster& raster) {
    BITMAPINFO bmi{};
    auto& h = bmi.bmiHeader;
    h.biSize = sizeof(h);
    h.biWidth = raster.tile.clip.w;
    h.biHeight = -raster.tile.clip.h;
    h.biPlanes = 1;
    h.biBitCount = 32;
    h.biCompression = BI_RGB;
    return bmi;
}
PrintLayout printLayout(Size points, PrinterArea area, bool actual, bool lowResolution) {
    if (!points.valid() || area.dpiX <= 0 || area.dpiY <= 0 || area.width <= 0 || area.height <= 0)
        fail(L"The printer reported invalid paper dimensions.");
    const double pw = points.w / 72., ph = points.h / 72.;
    const double scale =
        actual ? 1. : std::min(area.width / (area.dpiX * pw), area.height / (area.dpiY * ph));
    auto pixels = [](double n) {
        if (!std::isfinite(n) || n > 100000000.)
            fail(L"This page is too large to print at this size.");
        return std::max(1, int(std::round(n)));
    };
    int w = pixels(pw * scale * area.dpiX), h = pixels(ph * scale * area.dpiY);
    Region target{actual ? -area.offsetX : (area.width - w) / 2,
                  actual ? -area.offsetY : (area.height - h) / 2, w, h};
    double dpi = lowResolution ? 150. * std::min(1., scale) : 300. * scale;
    return {target, pixels(pw * dpi), pixels(ph * dpi)};
}
void printDocument(HDC dc, const PrintPlan& plan, const MeasurePage& measure, const RasterPage& render,
                   const Cancel& stop, const Progress& progress) {
    if (!dc)
        fail(L"No printer is available.");
    auto ranges = normalizeRanges(plan.ranges, plan.totalPages);
    if (!ranges || plan.copies < 1 || plan.copies > 9999)
        fail(L"Invalid print ranges or copy count.");
    int64_t pages = 0;
    for (auto r : *ranges)
        pages += r.last - r.first + 1;
    pages *= plan.copies;
    if (pages > INT_MAX)
        fail(L"Too many pages in this print job.");
    check(stop);
    PrinterArea area{GetDeviceCaps(dc, HORZRES),         GetDeviceCaps(dc, VERTRES),
                     GetDeviceCaps(dc, PHYSICALOFFSETX), GetDeviceCaps(dc, PHYSICALOFFSETY),
                     GetDeviceCaps(dc, LOGPIXELSX),      GetDeviceCaps(dc, LOGPIXELSY)};
    DOCINFOW doc{sizeof(DOCINFOW)};
    doc.lpszDocName = plan.title.c_str();
    doc.lpszOutput = plan.output.empty() ? nullptr : plan.output.c_str();
    if (StartDocW(dc, &doc) <= 0) {
        if (GetLastError() == ERROR_CANCELLED)
            canceled();
        systemError(L"Windows could not start the print job.");
    }
    int done = 0;
    try {
        auto sheet = [&](int page) {
            check(stop);
            if (progress)
                progress(++done, int(pages));
            auto layout = printLayout(measure(page), area, plan.actual, plan.lowResolution);
            auto t = layout.target;
            check(stop);
            if (StartPage(dc) <= 0)
                systemError(L"The printer could not start a page.");
            SetStretchBltMode(dc, HALFTONE);
            SetBrushOrgEx(dc, 0, 0, nullptr);
            // Only rasterize paper-intersecting pixels. Shared, rounded edges
            // prevent gaps at non-integer driver scale factors.
            auto dx = [&](int px) { return t.x + int(std::round(double(px) * t.w / layout.width)); };
            auto dy = [&](int py) { return t.y + int(std::round(double(py) * t.h / layout.height)); };
            const int bandW = std::min(layout.width, 4096);
            const int bandH = std::min(1024, int(1024 * 1024 / bandW));
            for (int y = 0; y < layout.height && dy(y) < area.height; y += bandH) {
                int h = std::min(bandH, layout.height - y);
                if (dy(y + h) <= 0)
                    continue;
                for (int x = 0; x < layout.width && dx(x) < area.width; x += bandW) {
                    check(stop);
                    int w = std::min(bandW, layout.width - x);
                    if (dx(x + w) <= 0)
                        continue;
                    auto data =
                        render({0, page, layout.width, layout.height, 0, {x, y, w, h}, Purpose::Print});
                    check(stop);
                    if (!data)
                        fail(L"A print band could not be rendered.");
                    auto bmi = bitmapInfo(*data);
                    int result = StretchDIBits(dc, dx(x), dy(y), dx(x + w) - dx(x), dy(y + h) - dy(y), 0, 0,
                                               w, h, data->pixels.get(), &bmi, DIB_RGB_COLORS, SRCCOPY);
                    if (!result || result == int(GDI_ERROR))
                        systemError(L"The printer could not accept a page image.");
                }
            }
            check(stop);
            if (EndPage(dc) <= 0)
                systemError(L"The printer could not finish this page.");
        };
        for (int pass = 0; pass < (plan.collate ? plan.copies : 1); ++pass)
            for (auto range : *ranges)
                for (int i = range.first; i <= range.last; ++i)
                    for (int copy = 0; copy < (plan.collate ? 1 : plan.copies); ++copy)
                        sheet(i - 1);
        check(stop);
    } catch (...) {
        AbortDoc(dc);
        throw;
    }
    if (EndDoc(dc) <= 0)
        systemError(L"Windows could not finish the print job.");
}
} // namespace pdf
