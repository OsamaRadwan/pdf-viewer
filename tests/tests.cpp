#ifdef _WIN32
#include "worker.h"
#include <winioctl.h>
#include <psapi.h>
#include <winspool.h>
#else
#include "engine.h"
#include <sys/resource.h>
#endif
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <array>
#include <thread>
#include <stdexcept>
#include <functional>
#include <numeric>

namespace fs = std::filesystem;
using namespace pdf;
void editorChecks(const fs::path& scratch);
namespace {
#define REQUIRE(...)                                                                                         \
    do {                                                                                                     \
        if (!(__VA_ARGS__))                                                                                  \
            throw std::runtime_error(#__VA_ARGS__ " at line " + std::to_string(__LINE__));                   \
    } while (false)
std::wstring fixture(const wchar_t* name) {
    return fullPath(std::wstring(L".build/fixtures/") + name);
}
fs::path scratch;
template <class F> void rejects(F tryIt, std::wstring_view part = L"") {
    try {
        tryIt();
    } catch (const Problem& e) {
        if (e.message.find(part) == e.message.npos) {
            fwprintf(stderr, L"Unexpected error %ls\n", e.message.c_str());
            throw;
        }
        return;
    }
    throw std::runtime_error("expected a rejection");
}
std::string read(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input)
        throw std::runtime_error("test file missing");
    return {std::istreambuf_iterator<char>(input), {}};
}
#ifdef _WIN32
void write(const fs::path& file, const std::string& contents) {
    std::ofstream out(file, std::ios::binary);
    out.write(contents.data(), contents.size());
    REQUIRE(bool(out));
}
#endif
void validation() {
    REQUIRE(pageNumber(L" 0005 ", 10) == 5);
    for (auto v : {L"-5", L"1.0", L"x", L"", L"0", L"20", L"99999999999999"})
        REQUIRE(!pageNumber(v, 10));
    REQUIRE(zoomValue(L"25%") == .25 && zoomValue(L"800") == 8 && zoomValue(L" 125.5 %") == 1.255);
    for (auto v : {L"nan", L"800.01%", L"2e2", L"24.99", L"0", L"-50%", L"50% extra"})
        REQUIRE(!zoomValue(v));
    auto ranges = parseRanges(L" 2–5, 8, 11-13, 3, 2-4, 1, 12-14 ", 15);
    REQUIRE(ranges && *ranges == std::vector<Range>{{1, 5}, {8, 8}, {11, 14}});
    for (auto bad : {L"", L"1,", L",1", L"-1", L"0", L"10-5", L"1-4,20", L"1-3-5", L"1,,2"})
        REQUIRE(!parseRanges(bad, 15));
    for (auto v :
         {L"https://example.org", L"http://example.org:8090/q?v=%D8%A7", L"HTTPS://example.org/path#anchor"})
        REQUIRE(validWebAddress(v));
    for (auto v : {L"file://example.org", L"javascript:alert(1)", L"mailto:sample@example.org", L"https://",
                   L"https://host\\file", L" http://example.org", L"https://user@site", L"https://site/ a",
                   L"https://example.org/%xz", L"http://example.org:\n80", L"https://\u202eexample.org",
                   L"http:///test", L"shell:open", L"data:text/plain,test"})
        REQUIRE(!validWebAddress(v));
#ifdef _WIN32
    auto fit = printLayout({612, 792}, {2400, 3150, 75, 75, 300, 300}, false, false);
    REQUIRE(fit.target == Region{0, 22, 2400, 3106});
    auto actual = printLayout({612, 792}, {2400, 3150, 75, 75, 300, 300}, true, false);
    REQUIRE(actual.target == Region{-75, -75, 2550, 3300});
    auto low = printLayout({612, 792}, {5100, 6600, 0, 0, 600, 600}, false, true);
    REQUIRE(low.width == 1275 && low.height == 1650);
    puts("PASS page, zoom, normalized ranges, validated URI schemes, fit, actual and restricted print "
         "dimensions");
#else
    puts("PASS page, zoom, normalized ranges and validated URI schemes");
#endif
}
void geometry() {
    for (int dpi : {96, 144, 192, 288}) {
        Layout l;
        l.opts = {Fit::Manual, 2, 0, dpi, true};
        l.width = 1000;
        l.height = 790;
        l.reset(2000, 118, {612, 792});
        l.scroll(125, l.y + 310);
        Point at{365, 425};
        auto pos = l.anchor(at);
        REQUIRE(pos.page == 118);
        for (int i = 0; i < 118; ++i)
            l.setSize(i, {800, 500});
        l.opts.zoom = 4;
        l.reflow();
        l.restore(pos, at);
        auto after = l.anchor(at);
        REQUIRE(after.page == 118 && fabs(pos.uv.y - after.uv.y) < .001 &&
                fabs(pos.uv.x - after.uv.x) < .001);
        for (int rotation = 0; rotation < 4; ++rotation) {
            l.opts.rotation = rotation;
            l.reflow();
            auto f = l.frame(118);
            auto p = f.device({.25, .75}, rotation);
            auto actual = f.unscaled(p, rotation);
            REQUIRE(std::abs(actual.x - .25) < 1.e-8 && std::abs(actual.y - .75) < 1.e-8);
            auto turn = rotate(Point{.25, .75}, rotation);
            Point expected[] = {{.25, .75}, {.25, .25}, {.75, .25}, {.75, .75}};
            REQUIRE(turn.x == expected[rotation].x && turn.y == expected[rotation].y);
        }
        l.opts.rotation = 0;
        l.opts.zoom = 8;
        l.opts.continuous = false;
        l.reset(1, 0, {14400, 14400});
        l.scroll(l.maxX() / 2, l.maxY() / 2);
        auto keys = l.tiles(1, 0);
        REQUIRE(keys.size() <= 9 && !keys.empty());
        for (auto& key : keys)
            REQUIRE(key.bytes() <= MiB && key.clip.x > 10000);
    }
    History h;
    for (int i = 0; i < 60; ++i)
        h.push({i, {}});
    for (int i = 59; i >= 10; --i)
        REQUIRE(h.move({i + 1, {}}, false)->page == i);
    REQUIRE(!h.canBack() && h.canForward());
    REQUIRE(h.move({10, {}}, true)->page == 11);
    h.push({9, {}});
    REQUIRE(!h.canForward());
    Version now{101, 8, 21};
    REQUIRE(now.accepts({101, 8, 21}, true, true));
    REQUIRE(!now.accepts({99, 8, 21}, false, false));
    REQUIRE(!now.accepts({101, 7, 21}, true, false));
    REQUIRE(!now.accepts({101, 8, 20}, false, true));
#ifdef _WIN32
    Pending queue;
    for (int i = 0; i < 20; ++i) {
        Job j{Kind::Outline};
        j.parent = i;
        REQUIRE(queue.add(std::move(j)) == (i < maxJobs));
        REQUIRE(queue.size() <= maxJobs);
    }
    REQUIRE(queue.add(Job{Kind::Navigate}) && queue.pop().kind == Kind::Navigate);
    REQUIRE(queue.add(Job{Kind::Open}) && queue.size() == 1);
    REQUIRE(queue.add(Job{Kind::Close}) && queue.pop().kind == Kind::Close);
    REQUIRE(queue.size() == 0);
    for (int i = 0; i < 20; ++i) {
        Job j{Kind::Screen};
        j.page = i;
        queue.add(std::move(j));
    }
    REQUIRE(queue.size() == 1 && queue.pop().page == 19);
    puts("PASS mixed geometry, pointer anchor, crop-independent rotations, giant tile clip, 50 jumps, "
         "generations, coalescing and queue cap");
#else
    puts("PASS mixed geometry, anchor, rotations, tile clipping, history and generations");
#endif
}
void caches() {
    Tile t{1, 0, 512, 512, 0, {0, 0, 512, 512}};
    Cache cache(2 * MiB);
    Tile second = t;
    second.page = 1;
    Tile third = t;
    third.page = 2;
    REQUIRE(cache.put(Raster::make(t)));
    REQUIRE(cache.put(Raster::make(second)));
    REQUIRE(cache.size() == 2 * MiB && cache.get(t));
    REQUIRE(cache.put(Raster::make(third)));
    REQUIRE(!cache.get(second) && cache.get(t) && cache.get(third));
    REQUIRE(!Raster::make({1, 0, 1000000, 1000000, 0, {0, 0, 1000000, 1000000}}));
    REQUIRE(!Raster::make({1, 0, 100, 100, 0, {15, 0, 99, 20}}));
    REQUIRE(!Raster::make({1, 0, 100, 100, 0, {-1, 0, 1, 20}}));
    std::vector<std::unique_ptr<Raster>> flight;
    for (int i = 0; i < 16; ++i) {
        flight.push_back(Raster::make(t));
        REQUIRE(flight.back());
    }
    REQUIRE(!Raster::make(t) && rasterFlight.current() == flightBudget);
    flight.clear();
    cache.clear();
    REQUIRE(rasterFlight.current() == 0);
    puts("PASS LRU order, byte accounting, invalid surfaces and aggregate 16 MiB in-flight rejection");
}
#ifdef _WIN32
void preferences() {
    auto path = scratch / L"settings.dat";
    Preferences prefs(path);
    auto s = prefs.load();
    REQUIRE(!s.restore && !s.recent && s.continuous && s.entries.empty());
    s = prefs.change([](Settings& s) {
        s.remember(L"D:\\private-doc.pdf", 8);
        s.zoom = 1.5;
    });
    REQUIRE(s.entries.empty() && fs::file_size(path) == 48 && prefs.load().zoom == 1.5);
    prefs.change([](Settings& s) {
        s.privacy(true, true, false);
        for (int i = 0; i < 28; ++i)
            s.remember(L"D:\\ملف " + std::to_wstring(i) + L".pdf", i);
    });
    s = prefs.load();
    REQUIRE(s.entries.size() == 20 && s.remembered(L"D:\\ملف 27.pdf") == 27);
    REQUIRE(s.remembered(L"D:\\ملف 3.pdf") == 0);
    prefs.change([](Settings& s) { s.privacy(true, false, false); });
    for (auto& e : prefs.load().entries)
        REQUIRE(e.page == 0);
    prefs.change([](Settings& s) { s.privacy(false, true, true); });
    REQUIRE(prefs.load().entries.empty());
    std::vector<std::thread> threads;
    for (int i = 0; i < 6; ++i)
        threads.emplace_back([&, i] {
            prefs.change([=](Settings& s) { s.remember(L"D:\\test-" + std::to_wstring(i) + L".pdf", i); });
        });
    for (auto& t : threads)
        t.join();
    REQUIRE(prefs.load().entries.size() == 6);
    prefs.change([](Settings& s) {
        for (int i = 0; i < 20; ++i)
            s.remember(L"D:\\" + std::wstring(7500, L'x') + std::to_wstring(i), i);
    });
    REQUIRE(fs::file_size(path) <= 65536 && prefs.load().entries.size() <= 4);
    auto broken = read(path);
    broken.back() ^= 1;
    write(path, broken);
    REQUIRE(!prefs.load().restore && prefs.load().entries.empty());
    write(path, std::string(65537, '1'));
    REQUIRE(prefs.load().entries.empty() && !prefs.load().recent && !prefs.load().restore);
    puts("PASS defaults, opt-in privacy, clear, Unicode history, 20 entries, 64 KiB, concurrent updates and "
         "corrupt settings");
}
void storage() {
    auto original = scratch / L"source ملف.pdf", moved = scratch / L"moved.pdf";
    auto link = scratch / L"link.pdf", copy = scratch / L"copy.pdf", target = scratch / L"existing.pdf";
    auto bytes = read(fixture(L"o03.pdf"));
    write(original, bytes);
    write(target, "existing");
    {
        Source file(original);
        REQUIRE(!fs::exists(copy));
        REQUIRE(CreateHardLinkW(link.c_str(), original.c_str(), nullptr));
        rejects([&] { copyPdf(file, original, true); }, L"different");
        rejects([&] { copyPdf(file, link, true); }, L"open PDF");
        rejects([&] { copyPdf(file, target, false); }, L"exists");
        REQUIRE(read(target) == "existing");
        Handle writer(CreateFileW(original.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, 0, nullptr));
        REQUIRE(!writer);
        fs::rename(original, moved);
        write(original, "path now contains a different version");
        fs::remove(moved);
        copyPdf(file, copy, false);
        REQUIRE(read(copy) == bytes && read(original) != bytes);
        copyPdf(file, target, true);
        REQUIRE(read(target) == bytes);
        rejects([&] { copyPdf(file, scratch / L"missing" / L"copy.pdf", false); });
        REQUIRE(read(link) == bytes);
    }
    auto longFile = fixture(L"s01-long.pdf");
    {
        Source file(longFile);
        bool cancel = false;
        rejects(
            [&] { copyPdf(file, target, true, [&] { return cancel; }, [&](int, int) { cancel = true; }); },
            L"Canceled");
        REQUIRE(read(target) == bytes);
        // An existing reader denies delete sharing. The final rename must fail
        // even though writing the entire temporary file succeeded.
        {
            Handle denyReplace(CreateFileW(target.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
            REQUIRE(denyReplace);
            rejects([&] { copyPdf(file, target, true); }, L"destination");
        }
        REQUIRE(read(target) == bytes);
        // Inject a disk-full failure after real writes without filling a disk.
        rejects(
            [&] {
                copyPdf(file, target, true, {}, [](int percent, int) {
                    if (percent >= 10)
                        systemError(L"Injected disk full", ERROR_DISK_FULL);
                });
            },
            L"Injected disk full");
        REQUIRE(read(target) == bytes);
        auto newer = scratch / L"newer.pdf";
        write(newer, "external replacement");
        rejects(
            [&] {
                copyPdf(file, target, true, {}, [&](int percent, int) {
                    if (percent >= 10 && fs::exists(newer)) {
                        REQUIRE(MoveFileExW(newer.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING));
                    }
                });
            },
            L"changed during the save");
        REQUIRE(read(target) == "external replacement");
        puts("PASS disk-full injection, denied final rename and destination substituted during a copy");
        for (auto& f : fs::directory_iterator(scratch))
            REQUIRE(!f.path().filename().wstring().starts_with(L".pdfview-"));
        std::array<char, 32> buffer{};
        REQUIRE(!file.read(file.size() - 3, buffer.data(), 32));
        REQUIRE(!file.read(UINT64_MAX, buffer.data(), 32));
        std::thread concurrent([&] { copyPdf(file, target, true); });
        bool correct = true;
        for (int i = 0; i < 250; ++i) {
            correct &= file.read(0, buffer.data(), 32) && memcmp(buffer.data(), "%PDF-", 5) == 0;
        }
        concurrent.join();
        REQUIRE(correct && read(target) == read(longFile));
    }
    {
        Handle deny(CreateFileW(original.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr));
        REQUIRE(deny);
        rejects([&] { Source locked(original); }, L"stable read-only");
    }
    {
        auto path = scratch / L"oversized.pdf";
        Handle sparse(
            CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        DWORD returned{};
        REQUIRE(sparse &&
                DeviceIoControl(sparse.get(), FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &returned, nullptr));
        LARGE_INTEGER where{};
        where.QuadPart = maxFile + 1;
        REQUIRE(SetFilePointerEx(sparse.get(), where, nullptr, FILE_BEGIN) && SetEndOfFile(sparse.get()));
        sparse.close();
        rejects([&] { Source huge(path); }, L"2 GiB");
        fs::remove(path);
    }
    puts("PASS stable reads after rename/replacement/deletion, concurrent copy, same path, hard link, "
         "overwrite, cancellation, locked and oversized files");
}
void bitmap(const std::wstring& path, const Raster& picture) {
    BITMAPFILEHEADER file{};
    auto info = bitmapInfo(picture);
    file.bfType = 0x4d42;
    file.bfOffBits = sizeof(file) + sizeof(info.bmiHeader);
    file.bfSize = DWORD(file.bfOffBits + picture.tile.bytes());
    std::ofstream stream(fs::path(path), std::ios::binary);
    stream.write(reinterpret_cast<const char*>(&file), sizeof(file));
    stream.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(info.bmiHeader));
    stream.write(reinterpret_cast<const char*>(picture.pixels.get()), picture.tile.bytes());
    REQUIRE(bool(stream));
}
#endif
void corpus() {
    struct File {
        const wchar_t* name;
        int count;
    };
    File cases[] = {{L"o01.pdf", 1},           {L"o02 دليل المدينة.pdf", 2},
                    {L"o03.pdf", 3},           {L"o04.pdf", 5},
                    {L"o05.pdf", 8},           {L"o06.pdf", 12},
                    {L"o07.pdf", 20},          {L"o08.pdf", 30},
                    {L"o09.pdf", 64},          {L"o10.pdf", 100},
                    {L"m01-arabic.pdf", 1},    {L"m02-mixed-scan.pdf", 2},
                    {L"m03-sizes.pdf", 5},     {L"m04-links.pdf", 4},
                    {L"m05-form.pdf", 1},      {L"m06-annot.pdf", 1},
                    {L"m07-protected.pdf", 3}, {L"m08-lowres.pdf", 3},
                    {L"s01-long.pdf", 2000},   {L"s02-scan.pdf", 31},
                    {L"s03-poster.pdf", 1},    {L"s04-mixed.pdf", 300},
                    {L"s05-vector.pdf", 4},    {L"s06-mapping.pdf", 1}};
    for (int i = 0; i < int(std::size(cases)); ++i) {
        auto file = cases[i];
        Password pass;
        wcscpy(pass.wide.data(), L"leaf");
        Document doc(fixture(file.name), i == 16 || i == 17 ? &pass : nullptr);
        REQUIRE(doc.info().pages == file.count);
        if (i == 16 || i == 17)
            REQUIRE(!pass.wide[0] && !pass.utf8[0]);
        for (int page : {0, file.count - 1}) {
            auto size = doc.size(page);
            auto t = previewTile(1, page, size, 0, 612, 792, Purpose::Screen);
            auto image = doc.render(t);
            REQUIRE(image && image->tile.clip.w <= 612 && image->tile.clip.h <= 792);
            size_t dark = 0;
            for (size_t n = 0; n < t.bytes() / 4; ++n)
                dark += (image->pixels[n] & 0xffffff) < 0xe0e0e0;
            REQUIRE(dark > 500);
#ifdef _WIN32
            if (page == 0 && (i == 0 || (i >= 10 && i <= 15)))
                bitmap(L".build\\render-" + std::to_wstring(i) + L".bmp", *image);
#endif
            auto clipped = t;
            clipped.clip = {57, 28, 196, 161};
            auto band = doc.render(clipped);
            int difference = 0;
            for (int y = 2; y < clipped.clip.h - 2; ++y)
                for (int x = 2; x < clipped.clip.w - 2; ++x)
                    difference += image->pixels[(y + 28) * t.width + x + 57] != band->pixels[y * 196 + x];
            REQUIRE(difference < 250);
        }
        if (i < 10 || i == 18) {
            REQUIRE(doc.find({L"End of trail", false, true, file.count - 1}));
            REQUIRE(!doc.find({L"end of trail", false, true, file.count - 1}));
            REQUIRE(doc.find({L"end of trail", true, false, file.count - 1}));
        }
        if (i == 10) {
            auto value = doc.text(0, true);
            REQUIRE(value->value.find(L"مرحبا") != value->value.npos);
            auto match = doc.find({L"مرحبا"});
            REQUIRE(match && !match->boxes.empty());
        }
        if (i == 11)
            REQUIRE(doc.text(0, false)->value.empty() && doc.find({L"Observation", false, false, 1}));
        if (i == 12) {
            REQUIRE(doc.size(1).w == 595 && doc.size(1).h == 842);
            REQUIRE(doc.size(2).w == 480 && doc.size(2).h == 819);
            REQUIRE(doc.size(4).w == 600);
        }
        if (i == 13) {
            auto links = doc.links(0);
            REQUIRE(links.size() == 3 && links[0].target.page == 3 && !links[2].target.enabled());
            auto roots = doc.children(0);
            REQUIRE(roots.size() == 2 && roots.front().children &&
                    doc.children(roots.front().id).size() == 2);
        }
        if (i == 14)
            REQUIRE(doc.info().hasForms && doc.properties().author == L"Viewer Test Lab");
        if (i == 16) {
            REQUIRE(!doc.info().canPrint && !doc.info().canCopy);
            rejects([&] { doc.text(0, true); }, L"restricted");
            rejects([&] { doc.render({1, 0, 100, 100, 0, {0, 0, 100, 100}, Purpose::Print}); },
                    L"restricted");
            auto dest = scratch / L"encrypted-copy.pdf";
            copyPdf(*doc.info().source, dest.wstring(), false);
            REQUIRE(read(dest) == read(fixture(file.name)));
        }
        if (i == 17) {
            REQUIRE(doc.info().canPrint && doc.info().lowResolution && doc.info().canCopy);
            rejects([&] { doc.render({1, 0, 2550, 3300, 0, {0, 0, 128, 128}, Purpose::Print}); },
                    L"low-resolution");
        }
        if (i == 19)
            REQUIRE(doc.text(12, false)->value.empty());
        if (i == 20) {
            auto poster = doc.render({1, 0, 153600, 153600, 0, {50176, 50176, 512, 512}});
            REQUIRE(poster && poster->tile.bytes() == MiB);
        }
        if (i == 22) {
            int calls = 0;
            rejects(
                [&] {
                    doc.render({1, 2, 2448, 3168, 0, {0, 2048, 1024, 1024}}, [&] { return ++calls >= 3; });
                },
                L"Canceled");
            REQUIRE(doc.render({1, 0, 512, 512, 0, {0, 0, 512, 512}}));
        }
        printf("fixture %02d: pages %d\n", i + 1, file.count);
    }
    puts("PASS 24/24 valid files, first and last page rendering, clipped raster comparison, Unicode, search, "
         "forms and restrictions");
}
void negatives() {
    for (auto path : {L"invalid.pdf", L"truncated.pdf", L"empty.pdf", L"zero-pages.pdf", L"absent.pdf"})
        rejects([&] { Document bad(fixture(path)); });
    rejects([&] { Document xfa(fixture(L"unsupported-xfa.pdf")); }, L"XFA");
    rejects([&] { Document crypt(fixture(L"unsupported-security.pdf")); }, L"unsupported security");
    {
        Document cyclic(fixture(L"cyclic-outline.pdf"));
        auto roots = cyclic.children(0);
        REQUIRE(roots.size() <= 1);
        if (!roots.empty())
            REQUIRE(cyclic.children(roots.front().id).empty());
        REQUIRE(cyclic.render(previewTile(1, 0, cyclic.size(0), 0, 320, 440, Purpose::Screen)));
    }
    Password wrong;
    wcscpy(wrong.wide.data(), L"wrong");
    bool refused = false;
    try {
        Document protectedFile(fixture(L"m07-protected.pdf"), &wrong);
    } catch (PasswordNeeded&) {
        refused = true;
    }
    REQUIRE(refused && !wrong.wide[0] && !wrong.utf8[0]);
    Document sample(fixture(L"o01.pdf"));
    Reservation pressure;
    REQUIRE(pressure.acquire(textBytes, textBudget - 512));
    rejects([&] { sample.text(0, true); }, L"16 MiB");
    rejects([&] { sample.find({L"guide"}); }, L"16 MiB");
    pressure.reset();
    REQUIRE(sample.text(0, true)->value.size() > 300);
    REQUIRE(rasterFlight.current() == 0 && textBytes.current() == 0);
    puts("PASS missing, empty, truncated, zero-page, invalid, XFA, unsupported security and wrong password. "
         "Recovered from text budget pressure.");
}
void largeText() {
    Document huge(fixture(L"text-limit.pdf"));
    rejects([&] { huge.text(0, true); }, L"16 MiB");
    REQUIRE(textBytes.current() == 0);
    REQUIRE(huge.render({1, 0, 10000, 10000, 0, {0, 0, 256, 256}}));
    puts("PASS 500,000-character page fails selection explicitly and remains renderable");
}
void largeStableReader() {
    auto testPath = scratch / L"large.pdf";
    auto renamed = scratch / L"original-scan.pdf";
    fs::create_hard_link(fixture(L"s02-scan.pdf"), testPath);
    Document scan(testPath.wstring());
    fs::rename(testPath, renamed);
    fs::copy_file(fixture(L"o01.pdf"), testPath);
    REQUIRE(scan.info().pages == 31);
    for (int i = 0; i < 31; ++i) {
        auto t = previewTile(1, i, scan.size(i), 0, 612, 792, Purpose::Screen);
        auto raster = scan.render(t);
        // The substituted path has one text page. The original version must
        // keep working across parser cache refreshes on the retained handle.
        REQUIRE(raster && scan.text(i, false)->value.empty());
        REQUIRE((raster->pixels[0] & 0xffffff) == 0xf8f8f8);
    }
    REQUIRE(Document(testPath.wstring()).info().pages == 1);
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX m{};
    REQUIRE(
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m)));
    REQUIRE(m.PeakPagefileUsage < 384 * MiB);
    printf("PASS 31 scan pages after path replacement, test process private peak %.2f MiB\n",
           m.PeakPagefileUsage / double(MiB));
#else
    struct rusage usage{};
    REQUIRE(getrusage(RUSAGE_SELF, &usage) == 0);
    printf("PASS 31 scan pages after path replacement, peak RSS %.2f MiB\n", usage.ru_maxrss / 1024.);
#endif
}
#ifdef _WIN32
// Opt-in driver inspection. No printer DC capable of receiving a page is
// needed. Consult locally installed driver settings without modifying them.
void printerCapabilities() {
    DWORD bytes{}, count{};
    EnumPrintersW(PRINTER_ENUM_LOCAL, nullptr, 2, nullptr, 0, &bytes, &count);
    if (!bytes) {
        puts("SKIP no local printer drivers available");
        return;
    }
    std::vector<BYTE> buffer(bytes);
    REQUIRE(EnumPrintersW(PRINTER_ENUM_LOCAL, nullptr, 2, buffer.data(), bytes, &bytes, &count));
    auto queues = reinterpret_cast<PRINTER_INFO_2W*>(buffer.data());
    int checked = 0;
    for (DWORD i = 0; i < count; ++i) {
        const auto& printer = queues[i];
        if (!printer.pDriverName || lstrcmpiW(printer.pDriverName, L"Microsoft IPP Class Driver"))
            continue;
        HDC dc = CreateICW(L"WINSPOOL", printer.pPrinterName, nullptr, printer.pDevMode);
        if (!dc) {
            printf("SKIP IPP information context unavailable, Windows error %lu\n", GetLastError());
            continue;
        }
        PrinterArea area{GetDeviceCaps(dc, HORZRES),         GetDeviceCaps(dc, VERTRES),
                         GetDeviceCaps(dc, PHYSICALOFFSETX), GetDeviceCaps(dc, PHYSICALOFFSETY),
                         GetDeviceCaps(dc, LOGPIXELSX),      GetDeviceCaps(dc, LOGPIXELSY)};
        int width = GetDeviceCaps(dc, PHYSICALWIDTH), height = GetDeviceCaps(dc, PHYSICALHEIGHT);
        DeleteDC(dc);
        auto cap = [&](WORD code) {
            return DeviceCapabilitiesW(printer.pPrinterName, printer.pPortName, code, nullptr,
                                       printer.pDevMode);
        };
        printf(
            "IPP driver %d, %dx%d DPI, paper %dx%d, printable %dx%d, left %d top %d right %d bottom %d px, "
            "max copies %d, duplex %d, collate %d\n",
            ++checked, area.dpiX, area.dpiY, width, height, area.width, area.height, area.offsetX,
            area.offsetY, width - area.width - area.offsetX, height - area.height - area.offsetY,
            cap(DC_COPIES), cap(DC_DUPLEX), cap(DC_COLLATE));
        REQUIRE(area.width > 0 && area.height > 0 && area.dpiX > 0 && area.dpiY > 0);
        REQUIRE(area.offsetX >= 0 && area.offsetY >= 0 && area.width + area.offsetX <= width + 1 &&
                area.height + area.offsetY <= height + 1);
        for (Size page : {Size{612, 792}, Size{595, 842}, Size{792, 612}, Size{432, 288}}) {
            auto fit = printLayout(page, area, false, false).target;
            REQUIRE(fit.x >= 0 && fit.y >= 0 && fit.w + fit.x <= area.width && fit.h + fit.y <= area.height);
            REQUIRE(std::abs(area.width - 2 * fit.x - fit.w) <= 1 &&
                    std::abs(area.height - 2 * fit.y - fit.h) <= 1);
            auto actual = printLayout(page, area, true, false).target;
            REQUIRE(actual.x == -area.offsetX && actual.y == -area.offsetY);
            REQUIRE(std::abs(double(actual.w) / area.dpiX - page.w / 72.) <= 1. / area.dpiX);
            REQUIRE(std::abs(double(actual.h) / area.dpiY - page.h / 72.) <= 1. / area.dpiY);
        }
    }
    puts(checked ? "PASS print layout on installed IPP drivers. No job submitted."
                 : "SKIP no local Microsoft IPP information contexts available.");
}
void printChecks() {
    auto output = fullPath(L".build\\print-ranges.pdf");
    Document mixed(fixture(L"m03-sizes.pdf"));
    auto run = [&](Document& doc, PrintPlan plan, bool cancelTest) {
        HDC dc = CreateDCW(L"WINSPOOL", L"Microsoft Print to PDF", nullptr, nullptr);
        REQUIRE(dc);
        struct Release {
            HDC dc;
            ~Release() { DeleteDC(dc); }
        } release{dc};
        int count = 0, bands = 0, maxW = 0;
        std::vector<int> sheets;
        auto job = [&] {
            printDocument(
                dc, plan,
                [&](int i) {
                    sheets.push_back(i);
                    return doc.size(i);
                },
                [&](Tile t) {
                    REQUIRE(t.use == Purpose::Print && t.rotation == 0 && t.bytes() <= 4 * MiB);
                    maxW = std::max(maxW, t.width);
                    ++bands;
                    return doc.render(t);
                },
                [&] { return cancelTest && bands >= 2; },
                [&](int current, int total) {
                    REQUIRE(current <= total);
                    count = current;
                });
        };
        if (cancelTest) {
            rejects(job, L"Canceled");
            REQUIRE(count == 1 && bands == 2);
        } else {
            job();
            REQUIRE(bands >= 1 && int(sheets.size()) == count);
            if (plan.lowResolution)
                REQUIRE(maxW <= 1275);
        }
        return sheets;
    };
    PrintPlan plan{L"Range check", output, {{2, 3}, {1, 2}, {3, 3}}, 5};
    REQUIRE(run(mixed, plan, false) == std::vector<int>{0, 1, 2});
    plan.output = fullPath(L".build\\print-current.pdf");
    plan.ranges = {{4, 4}};
    REQUIRE(run(mixed, plan, false) == std::vector<int>{3});
    plan.output = fullPath(L".build\\print-all.pdf");
    plan.ranges = {{1, 5}};
    REQUIRE(run(mixed, plan, false) == std::vector<int>{0, 1, 2, 3, 4});
    plan.output = fullPath(L".build\\print-cancel.pdf");
    run(mixed, plan, true);
    rejects([&] { printDocument(nullptr, plan, {}, {}, {}, {}); }, L"printer");
    plan.output = fullPath(L".build\\print-copies.pdf");
    plan.copies = 2;
    plan.actual = true;
    plan.ranges = {{1, 1}};
    Document form(fixture(L"m05-form.pdf"));
    plan.totalPages = 1;
    REQUIRE(run(form, plan, false) == std::vector<int>{0, 0});
    Document annotation(fixture(L"m06-annot.pdf"));
    plan.copies = 1;
    plan.actual = false;
    plan.output = fullPath(L".build\\print-stamp.pdf");
    REQUIRE(run(annotation, plan, false) == std::vector<int>{0});
    Password pass;
    wcscpy(pass.wide.data(), L"leaf");
    Document restricted(fixture(L"m08-lowres.pdf"), &pass);
    plan.output = fullPath(L".build\\print-low-res.pdf");
    plan.lowResolution = true;
    plan.totalPages = 3;
    REQUIRE(run(restricted, plan, false) == std::vector<int>{0});
    puts("PASS Windows Print to PDF: all pages, page 4 only, normalized ranges, mixed sheets, two "
         "actual-size copies, annotations, low resolution and band cancellation");
}
} // namespace
int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    scratch = fs::absolute(L".build/test-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                           std::to_wstring(GetTickCount64()));
    fs::create_directories(scratch);
    int result = 0;
    std::thread worker([&] {
        try {
            if (argc == 2 && !wcscmp(argv[1], L"drivers")) {
                printerCapabilities();
                return;
            }
            if (argc == 2 && !wcscmp(argv[1], L"editor")) {
                Library lib;
                editorChecks(scratch);
                return;
            }
            validation();
            geometry();
            caches();
            preferences();
            storage();
            Library lib;
            negatives();
            editorChecks(scratch);
            corpus();
            largeStableReader();
            largeText();
            if (argc == 2 && !wcscmp(argv[1], L"print"))
                printChecks();
            REQUIRE(textBytes.current() == 0 && rasterFlight.current() == 0);
            puts("All deterministic checks passed.");
        } catch (const Problem& e) {
            fwprintf(stderr, L"Failure: %ls\n", e.message.c_str());
            result = 1;
        } catch (const std::exception& e) {
            fprintf(stderr, "Failure: %s\n", e.what());
            result = 1;
        } catch (...) {
            fprintf(stderr, "Unexpected failure\n");
            result = 1;
        }
    });
    worker.join();
    if (!result) {
        for (auto& f : fs::directory_iterator(scratch))
            if (f.is_regular_file())
                fs::remove(f);
        fs::remove(scratch);
    }
    return result;
}
#else
} // namespace
void readerChecks(const fs::path& temporary) {
    scratch = temporary;
    validation();
    geometry();
    caches();
    negatives();
    corpus();
    largeStableReader();
    largeText();
    REQUIRE(textBytes.current() == 0 && rasterFlight.current() == 0);
}
#endif
