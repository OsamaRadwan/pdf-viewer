#include "print.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <iostream>
#include <unistd.h>
#include <sys/stat.h>

namespace {
using namespace pdf;
#define EXPECT(...)                                                                                          \
    do {                                                                                                     \
        if (!(__VA_ARGS__))                                                                                  \
            throw std::runtime_error(#__VA_ARGS__ " on line " + std::to_string(__LINE__));                   \
    } while (false)

void reject(const std::function<void()>& action) {
    try {
        action();
    } catch (const Problem&) {
        return;
    }
    throw std::runtime_error("Request unexpectedly succeeded");
}
QByteArray read(const QString& path) {
    QFile file(path);
    EXPECT(file.open(QIODevice::ReadOnly));
    return file.readAll();
}
void write(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    EXPECT(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    EXPECT(file.write(bytes) == bytes.size());
}
std::wstring sample(QString name) {
    return (".build/fixtures/" + name).toStdWString();
}
void io() {
    QTemporaryDir temp(".build/storage-XXXXXX");
    EXPECT(temp.isValid());
    auto original = temp.filePath("café 空间 دليل.pdf"), other = temp.filePath("copy.pdf");
    auto hard = temp.filePath("hard"), symbolic = temp.filePath("link"), pipe = temp.filePath("pipe");
    auto path = original.toStdWString(), dest = other.toStdWString();
    auto bytes = read(".build/fixtures/o01.pdf");
    write(original, bytes);
    Source source(path);
    EXPECT(::link(QFile::encodeName(original), QFile::encodeName(hard)) == 0);
    EXPECT(::symlink(QFile::encodeName(QFileInfo(original).absoluteFilePath()),
                     QFile::encodeName(symbolic)) == 0);
    EXPECT(::mkfifo(QFile::encodeName(pipe), 0600) == 0);
    reject([&] { Source f(pipe.toStdWString()); });
    reject([&] { Source f(temp.path().toStdWString()); });
    reject([&] { copyPdf(source, hard.toStdWString(), true); });
    reject([&] { copyPdf(source, symbolic.toStdWString(), true); });
    reject([&] { copyPdf(source, pipe.toStdWString(), true); });
    reject([&] { copyPdf(source, path, true); });
    reject([&] { copyPdf(source, dest, false, [] { return true; }); });
    EXPECT(!QFileInfo::exists(other));
    copyPdf(source, dest, false);
    EXPECT(read(other) == bytes);
    struct stat mode {};
    EXPECT(stat(QFile::encodeName(other), &mode) == 0 && (mode.st_mode & 0777) == 0600);
    reject([&] { copyPdf(source, dest, false); });
    write(other, "untouched");
    reject([&] {
        writePdf(
            source, dest, true, {}, [](const WriteBlock& writer) { writer("invalid", 7); },
            [](const std::wstring& name) { Document invalid(name); });
    });
    EXPECT(read(other) == "untouched");
    reject([&] { copyPdf(source, dest, true, {}, [&](int, int) { write(other, "concurrently changed"); }); });
    EXPECT(read(other) == "concurrently changed");
    copyPdf(source, dest, true);
    EXPECT(bytes == read(other) && bytes == read(original));
    int ticks = 0;
    reject([&] { copyPdf(source, dest, true, [&] { return ++ticks >= 3; }); });
    EXPECT(bytes == read(other) && bytes == read(original));
    EXPECT(QDir(temp.path()).entryList({".pdfviewer-*"}, QDir::Files | QDir::Hidden).isEmpty());
    write(original, "modified in place");
    EXPECT(!source.unchanged());
    char block[2];
    EXPECT(!source.read(0, block, 2));
    reject([&] { copyPdf(source, dest, true); });
    EXPECT(bytes == read(other));
    QFile sparse(temp.filePath("huge.pdf"));
    EXPECT(sparse.open(QIODevice::WriteOnly) && sparse.resize(maxFile + 1));
    sparse.close();
    reject([&] { Source f(sparse.fileName().toStdWString()); });
    puts(
        "PASS Linux paths, private copies, FIFOs, links, cancellation, validation, conflicts and file limit");
}
void output(Document& doc, QString filename, int count, QPrinter::PrintRange range = QPrinter::AllPages,
            int index = 0, bool actual = false, bool reverse = false) {
    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(filename);
    printer.setPageSize(QPageSize(QPageSize::Letter));
    printer.setResolution(300);
    if (range == QPrinter::PageRange) {
        QPageRanges pages;
        pages.addRange(1, 2);
        pages.addPage(2);
        pages.addPage(4);
        printer.setPageRanges(pages);
    }
    printer.setPrintRange(range);
    if (reverse)
        printer.setPageOrder(QPrinter::LastPageFirst);
    EXPECT(viewer::printDocument(doc, printer, index, true, actual) == count);
    Document printed(filename.toStdWString());
    EXPECT(printed.info().pages == count);
    EXPECT(std::abs(printed.size(0).w - 612) < 1);
    auto proof = printed.render(previewTile(1, 0, printed.size(0), 0, 306, 396, Purpose::Screen));
    EXPECT(std::count_if(proof->pixels.get(), proof->pixels.get() + proof->tile.bytes() / 4,
                         [](uint32_t pixel) { return (pixel & 0xffffff) < 0xcccccc; }) > 100);
}
void printing() {
    Document links(sample("m04-links.pdf"));
    output(links, ".build/ranges.pdf", 3, QPrinter::PageRange, 0, false, true);
    output(links, ".build/current.pdf", 1, QPrinter::CurrentPage, 3, true);
    Document different(sample("m03-sizes.pdf"));
    output(different, ".build/mixed.pdf", 5);
    Document form(sample("m05-form.pdf"));
    output(form, ".build/form.pdf", 1);
    Document annot(sample("m06-annot.pdf"));
    output(annot, ".build/annotations.pdf", 1);
    Password pass;
    wcscpy(pass.wide.data(), L"leaf");
    Document low(sample("m08-lowres.pdf"), &pass);
    output(low, ".build/low.pdf", 1, QPrinter::CurrentPage, 0);
    wcscpy(pass.wide.data(), L"leaf");
    Document restricted(sample("m07-protected.pdf"), &pass);
    auto match = restricted.find({L"trees"});
    EXPECT(match && match->original.empty() && !match->boxes.empty());
    QString guard = ".build/print-guard.pdf";
    write(guard, "keep");
    reject([&] { output(restricted, guard, 3); });
    EXPECT(read(guard) == "keep");
    auto original = QString::fromStdWString(links.info().source->path);
    auto before = read(original);
    reject([&] { output(links, original, 1, QPrinter::CurrentPage); });
    EXPECT(read(original) == before);
    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(guard);
    int completed = 0;
    reject([&] {
        viewer::printDocument(
            links, printer, 0, true, false, [&] { return completed > 0; },
            [&](int done, int) { completed = done; });
    });
    EXPECT(completed == 1 && read(guard) == "keep");
    puts("PASS Linux PDF printing, ranges, current page, actual size, forms, stamps, permissions and cancel");
}
} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    try {
        Library lib;
        io();
        printing();
        EXPECT(!rasterFlight.current() && !textBytes.current());
        std::cout << "Peak raster in flight " << rasterFlight.highWater() / double(MiB) << " MiB\n";
        return 0;
    } catch (const Problem& error) {
        std::cerr << QString::fromStdWString(error.message).toStdString() << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    } catch (const PasswordNeeded&) {
        std::cerr << "Unexpected password challenge\n";
    }
    return 1;
}
