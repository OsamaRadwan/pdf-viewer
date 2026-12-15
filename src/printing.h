#pragma once
#include "storage.h"

namespace pdf {
struct PrintPlan {
    std::wstring title, output;
    std::vector<Range> ranges;
    int totalPages = 0, copies = 1;
    bool actual{}, lowResolution{}, collate = true;
};
struct PrinterArea {
    int width{}, height{}, offsetX{}, offsetY{}, dpiX{}, dpiY{};
};
struct PrintLayout {
    Region target;
    int width{}, height{};
};
using MeasurePage = std::function<Size(int)>;
using RasterPage = std::function<std::unique_ptr<Raster>(Tile)>;
PrintLayout printLayout(Size points, PrinterArea area, bool actual, bool lowResolution);
BITMAPINFO bitmapInfo(const Raster& raster);
void printDocument(HDC dc, const PrintPlan& plan, const MeasurePage& measure, const RasterPage& render,
                   const Cancel& stop, const Progress& progress);
} // namespace pdf
