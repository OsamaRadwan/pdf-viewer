#include "engine.h"
#include "printing.h"
#include <psapi.h>
#include <cstdio>
#include <thread>
#include <chrono>
using namespace pdf;
using Clock = std::chrono::steady_clock;

void dump(const wchar_t* name, const Raster& picture) {
    auto info = bitmapInfo(picture);
    BITMAPFILEHEADER file{};
    file.bfType = 0x4d42;
    file.bfOffBits = sizeof(file) + sizeof(info.bmiHeader);
    file.bfSize = DWORD(file.bfOffBits + picture.tile.bytes());
    FILE* out = _wfopen(name, L"wb");
    if (!out)
        fail(L"Cannot create the test bitmap.");
    fwrite(&file, sizeof(file), 1, out);
    fwrite(&info.bmiHeader, sizeof(info.bmiHeader), 1, out);
    fwrite(picture.pixels.get(), picture.tile.bytes(), 1, out);
    fclose(out);
}
void measure(const char* label, Clock::time_point start) {
    PROCESS_MEMORY_COUNTERS_EX mem{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem), sizeof mem);
    printf("%s %.2f ms, private %.2f MiB, working %.2f MiB\n", label,
           std::chrono::duration<double, std::milli>(Clock::now() - start).count(),
           mem.PrivateUsage / double(MiB), mem.WorkingSetSize / double(MiB));
}
int wmain(int argc, wchar_t** argv) {
    bool success = false;
    auto start = Clock::now();
    std::thread engine([&] {
        try {
            Library lib;
            measure("library", start);
            Document doc(fullPath(L".build\\fixtures\\m05-form.pdf"));
            auto tile = previewTile(1, 0, doc.size(0), 0, 612, 792, Purpose::Screen);
            auto preview = doc.render(tile);
            measure("first page", start);
            dump(L".build\\form.bmp", *preview);
            auto content = doc.text(0, true);
            if (content->value.find(L"Survey record") == std::wstring::npos)
                fail(L"Missing text.");
            HWND window = CreateWindowW(L"STATIC", L"PDF Viewer prototype", WS_OVERLAPPEDWINDOW, 100, 100,
                                        640, 830, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (!window)
                systemError(L"Window failed.");
            HDC dc = GetDC(window);
            auto bmi = bitmapInfo(*preview);
            int lines = StretchDIBits(dc, 0, 0, 612, 792, 0, 0, 612, 792, preview->pixels.get(), &bmi,
                                      DIB_RGB_COLORS, SRCCOPY);
            ReleaseDC(window, dc);
            DestroyWindow(window);
            if (lines <= 0)
                fail(L"Presentation failed.");
            measure("native display", start);
            if (argc > 1) {
                auto printer = CreateDCW(L"WINSPOOL", L"Microsoft Print to PDF", nullptr, nullptr);
                PrintPlan plan{L"PDF Viewer fixture", fullPath(argv[1]), {{1, 1}}, 1};
                printDocument(
                    printer, plan, [&](int i) { return doc.size(i); }, [&](Tile t) { return doc.render(t); },
                    {}, {});
                DeleteDC(printer);
                measure("print to file", start);
            }
            Document ar(fullPath(L".build\\fixtures\\m01-arabic.pdf"));
            auto text = ar.text(0, false);
            for (auto ch : text->value)
                if (ch > 127)
                    printf("U+%04X ", unsigned(ch));
            puts("");
            Document link(fullPath(L".build\\fixtures\\m04-links.pdf"));
            printf("links %zu, roots %zu\n", link.links(0).size(), link.children(0).size());
            try {
                Document xfa(fullPath(L".build\\fixtures\\unsupported-xfa.pdf"));
                puts("XFA unexpectedly opened");
            } catch (Problem&) {
                puts("XFA rejected");
            }
            success = true;
        } catch (const Problem& err) {
            fwprintf(stderr, L"%ls\n", err.message.c_str());
        } catch (...) {
            puts("Prototype error");
        }
    });
    engine.join();
    return success ? 0 : 1;
}
