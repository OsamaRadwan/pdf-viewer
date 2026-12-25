#include "print.h"
#include "canvas.h"
#include <QFileInfo>
#include <QPainter>
#include <QTemporaryFile>

namespace viewer {
namespace {
std::vector<Range> printRanges(const QPrinter& printer, int current, int count) {
    std::vector<Range> ranges;
    switch (printer.printRange()) {
    case QPrinter::CurrentPage:
        ranges.push_back({current + 1, current + 1});
        break;
    case QPrinter::PageRange:
        for (auto range : printer.pageRanges().toRangeList())
            ranges.push_back({range.from, range.to});
        if (ranges.empty())
            ranges.push_back({printer.fromPage(), printer.toPage()});
        break;
    case QPrinter::AllPages:
        ranges.push_back({1, count});
        break;
    default:
        fail(L"Choose all pages, the current page or a page range.");
    }
    auto normalized = normalizeRanges(std::move(ranges), count);
    if (!normalized)
        fail(L"Choose a valid range of pages.");
    return *normalized;
}
void drawPage(Document& doc, QPrinter& printer, QPainter& painter, int page, bool actual,
              const Cancel& stop) {
    auto size = doc.size(page);
    double device = printer.resolution() / 72.;
    double w = printer.width(), h = printer.height();
    if (device <= 0 || w <= 0 || h <= 0)
        fail(L"Check the paper size and printer settings.");
    double fit = actual ? device : std::min(w / size.w, h / size.h);
    // Rasterize only the printable area. Keep peak allocation low even for
    // very large posters at actual size or printers reporting 1200 dpi.
    // Cap both the source raster and its effective resolution after the
    // printable margins scale the page down onto the physical sheet.
    double limit = doc.info().lowResolution ? 150. : 300.;
    double quality = std::min(fit, std::min(1., fit / device) * limit / 72.);
    int width = std::max(1, qRound(size.w * quality));
    int height = std::max(1, qRound(size.h * quality));
    double scale = fit / quality;
    double x = (w - width * scale) * .5, y = (h - height * scale) * .5;
    int l = std::max(0, int(std::floor(-x / scale))), t = std::max(0, int(std::floor(-y / scale)));
    int r = std::min(width, int(std::ceil((w - x) / scale))),
        b = std::min(height, int(std::ceil((h - y) / scale)));
    for (int top = t; top < b; top += 512)
        for (int left = l; left < r; left += 2048) {
            Region clip{left, top, std::min(r - left, 2048), std::min(b - top, 512)};
            auto pixels = doc.render({0, page, width, height, 0, clip, Purpose::Print}, stop);
            painter.drawImage(QRectF(x + left * scale, y + top * scale, clip.w * scale, clip.h * scale),
                              imageOf(*pixels));
        }
}
} // namespace
int printDocument(Document& doc, QPrinter& printer, int current, bool replace, bool actualSize,
                  const Cancel& stop, const Progress& progress) {
    check(stop);
    if (!doc.info().canPrint)
        fail(L"This PDF restricts printing.");
    auto ranges = printRanges(printer, current, doc.info().pages);
    int total = 0;
    for (auto r : ranges)
        total += r.last - r.first + 1;
    bool reverse = printer.pageOrder() == QPrinter::LastPageFirst;
    if (reverse)
        std::reverse(ranges.begin(), ranges.end());
    auto output = printer.outputFileName();
    QTemporaryFile staged;
    if (!output.isEmpty()) {
        if (!staged.open())
            fail(L"Cannot create the temporary print file.");
        staged.close();
        printer.setOutputFormat(QPrinter::PdfFormat);
        printer.setOutputFileName(staged.fileName());
    } else if (printer.outputFormat() == QPrinter::PdfFormat)
        fail(L"Choose a file for PDF output.");
    printer.setFullPage(false);
    QPainter painter;
    if (!painter.begin(&printer))
        fail(L"Cannot start printing. Check the printer and paper settings.");
    int count = 0;
    try {
        for (auto range : ranges) {
            for (int j = range.first; j <= range.last; ++j) {
                check(stop);
                if (count && !printer.newPage())
                    fail(L"Could not start the next printed page.");
                drawPage(doc, printer, painter, (reverse ? range.last - (j - range.first) : j) - 1,
                         actualSize, stop);
                ++count;
                if (progress)
                    progress(count, total);
            }
        }
        check(stop);
        if (!painter.end() || printer.printerState() == QPrinter::Error)
            fail(L"The printer could not finish the job.");
    } catch (...) {
        printer.abort();
        if (painter.isActive())
            painter.end();
        throw;
    }
    if (!output.isEmpty()) {
        QFile file(staged.fileName());
        if (!file.open(QIODevice::ReadOnly))
            fail(L"Could not read the print file.");
        writePdf(
            *doc.info().source, output.toStdWString(), replace, stop,
            [&](const WriteBlock& write) {
                QByteArray block(MiB, Qt::Uninitialized);
                for (;;) {
                    auto n = file.read(block.data(), block.size());
                    if (n < 0)
                        fail(L"Could not read the complete print file.");
                    if (!n)
                        break;
                    write(block.constData(), size_t(n));
                }
            },
            [&](const std::wstring& name) {
                Document verified(name);
                if (verified.info().pages != count)
                    fail(L"The printed PDF is incomplete.");
            });
    }
    return count;
}
} // namespace viewer
