// Black-box measurements of the portable binary. Runs only generated fixtures.
#include "ids.h"
#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <psapi.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <algorithm>

namespace fs = std::filesystem;
void verifyAccessibility(HWND frame);
void verifyExplorer(HWND viewer, const std::wstring& pdf);
using Clock = std::chrono::steady_clock;
namespace {
std::wstring desktopName, exe, prefix;
bool separateDesktop{}, failedExit{};
FILE *startup{}, *memory{}, *latency{};
double since(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
void ensure(bool ok, const char* reason) {
    if (!ok)
        throw std::runtime_error(std::string(reason) + " (last error " + std::to_string(GetLastError()) +
                                 ")");
}
std::wstring text(HWND child) {
    wchar_t buffer[512]{};
    DWORD_PTR result{};
    if (child)
        SendMessageTimeoutW(child, WM_GETTEXT, 512, LPARAM(buffer), SMTO_ABORTIFHUNG, 3000, &result);
    return buffer;
}
struct Viewer {
    HANDLE process{};
    DWORD id{};
    HWND window{};
    double readyMs = 0;
    Viewer(const Viewer&) = delete;
    Viewer& operator=(const Viewer&) = delete;
    PROCESS_MEMORY_COUNTERS_EX stats() const {
        PROCESS_MEMORY_COUNTERS_EX m{};
        ensure(GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m)),
               "GetProcessMemoryInfo");
        return m;
    }
    double cpuMs() const {
        FILETIME start{}, exit{}, kernel{}, user{};
        ensure(GetProcessTimes(process, &start, &exit, &kernel, &user), "GetProcessTimes");
        auto ticks = [](FILETIME t) { return (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
        return double(ticks(kernel) + ticks(user)) / 10000.;
    }
    std::wstring field(int id) const { return text(GetDlgItem(window, id)); }
    double send(UINT message, WPARAM w, LPARAM l, HWND child = nullptr) {
        if (!child)
            child = window;
        auto start = Clock::now();
        DWORD_PTR result{};
        ensure(SendMessageTimeoutW(child, message, w, l, SMTO_ABORTIFHUNG, 5000, &result),
               "Application response timeout");
        return since(start);
    }
    void action(int command, const char* label = nullptr) {
        double ms = send(WM_COMMAND, command, 0);
        if (label)
            fprintf(latency, "%s,%d,%.5f\n", label, command, ms);
    }
    void waitReady() {
        auto begin = Clock::now();
        for (;;) {
            auto state = field(UI_STATUS);
            if (!state.starts_with(L"Opening") && !state.starts_with(L"Rendering") &&
                !state.starts_with(L"Searching") && !state.starts_with(L"Reading page") && !state.empty())
                return;
            ensure(since(begin) < 20000, "Request did not settle");
            Sleep(4);
        }
    }
    explicit Viewer(std::wstring path, HKEY openClass = nullptr, const std::wstring& program = exe) {
        STARTUPINFOW start{sizeof(start)};
        start.dwFlags = STARTF_USESHOWWINDOW;
        start.wShowWindow = separateDesktop ? SW_SHOWNORMAL : SW_HIDE;
        if (separateDesktop)
            start.lpDesktop = desktopName.data();
        PROCESS_INFORMATION info{};
        auto cmd = L"\"" + program + L"\"";
        if (!path.empty())
            cmd += L" \"" + path + L"\"";
        auto begin = Clock::now();
        if (openClass) {
            SHELLEXECUTEINFOW shell{sizeof(shell)};
            shell.fMask =
                SEE_MASK_CLASSKEY | SEE_MASK_NOASYNC | SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
            shell.hkeyClass = openClass;
            shell.lpVerb = L"open";
            shell.lpFile = path.c_str();
            shell.nShow = SW_HIDE;
            ensure(ShellExecuteExW(&shell) && shell.hProcess, "Shell open with private class");
            process = shell.hProcess;
            id = GetProcessId(process);
        } else {
            ensure(CreateProcessW(program.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                                  &start, &info),
                   "CreateProcess");
            process = info.hProcess;
            id = info.dwProcessId;
            CloseHandle(info.hThread);
        }
        try {
            // Wait for an initial message loop. No document is preloaded.
            WaitForInputIdle(process, 3000);
            auto target = fs::path(path).filename().wstring();
            for (;;) {
                if (!window) {
                    EnumWindows(
                        [](HWND h, LPARAM ptr) -> BOOL {
                            auto& v = *reinterpret_cast<Viewer*>(ptr);
                            DWORD pid{};
                            GetWindowThreadProcessId(h, &pid);
                            if (pid == v.id) {
                                wchar_t cls[80]{};
                                GetClassNameW(h, cls, 80);
                                if (!wcscmp(cls, L"LightweightPDFViewer.Window.1")) {
                                    v.window = h;
                                    return FALSE;
                                }
                            }
                            return TRUE;
                        },
                        LPARAM(this));
                }
                if (window && GetDlgItem(window, UI_OPEN)) {
                    wchar_t title[320]{};
                    GetWindowTextW(window, title, 320);
                    if (path.empty() || std::wstring_view(title).starts_with(target)) {
                        send(WM_NULL, 0, 0);
                        if (path.empty() ||
                            ((GetWindowLongPtrW(GetDlgItem(window, UI_CANVAS), GWL_STYLE) & WS_VISIBLE) &&
                             !field(UI_POSITION).empty())) {
                            RedrawWindow(window, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
                            break;
                        }
                    }
                }
                ensure(WaitForSingleObject(process, 0) == WAIT_TIMEOUT, "Viewer exited unexpectedly");
                ensure(since(begin) < 10000, "Viewer did not reach its first useful page");
                Sleep(1);
            }
            readyMs = since(begin);
        } catch (...) {
            close();
            throw;
        }
    }
    void close() {
        if (!process)
            return;
        if (window)
            PostMessageW(window, WM_CLOSE, 0, 0);
        if (WaitForSingleObject(process, 10000) != WAIT_OBJECT_0) {
            failedExit = true;
            fprintf(stderr, "FAIL: process %lu did not close\n", id);
        }
        DWORD code{};
        GetExitCodeProcess(process, &code);
        if (code) {
            failedExit = true;
            fprintf(stderr, "FAIL: process exited with %lu\n", code);
        }
        CloseHandle(process);
        process = nullptr;
    }
    ~Viewer() { close(); }
};
std::wstring pathOf(std::wstring_view label) {
    if (label.empty())
        return {};
    for (auto& file : fs::directory_iterator(L".build/fixtures")) {
        if (file.path().extension() == L".pdf" && file.path().filename().wstring().starts_with(label))
            return fs::absolute(file.path());
    }
    throw std::runtime_error("Fixture not found");
}
void shellOpen(const fs::path& profile) {
    // An application hive belongs to this process. No ProgID or preference is
    // registered. Ask the Windows shell to apply the same quoted open verb.
    ensure(SUCCEEDED(OleInitialize(nullptr)), "OLE for shell");
    struct Context {
        HKEY root{};
        ~Context() {
            if (root)
                RegCloseKey(root);
            OleUninitialize();
        }
    } hive;
    auto file = profile / "open-test.dat";
    ensure(!fs::exists(file) && RegLoadAppKeyW(file.c_str(), &hive.root, KEY_ALL_ACCESS, REG_PROCESS_APPKEY,
                                               0) == ERROR_SUCCESS,
           "Private shell class");
    auto command = L"\"" + exe + L"\" \"%1\"";
    ensure(RegSetKeyValueW(hive.root, L"shell\\open\\command", nullptr, REG_SZ, command.c_str(),
                           DWORD((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS,
           "Private open verb");
    Viewer document(pathOf(L"o02"), hive.root);
    std::wstring image(32768, 0);
    DWORD length = DWORD(image.size());
    ensure(QueryFullProcessImageNameW(document.process, 0, image.data(), &length), "Check shell process");
    image.resize(length);
    ensure(fs::equivalent(image, exe), "Unexpected shell handler");
    document.waitReady();
    ensure(document.field(UI_PAGE) == L"1" && document.field(UI_TOTAL) == L"/ 2", "Wrong shell document");
    puts("PASS Windows shell open verb, private class, Arabic filename and spaces, two-page document");
}
// A fresh set of input files for every launch, with the same names, contents
// and settings. This controls the application's own file identities and avoids
// priming them by reading through the system cache. Windows components, storage
// hardware, the prefetcher and any antivirus activity are not controlled.
struct FreshFiles {
    fs::path root;
    std::set<uint64_t> seen;
    int sample{};
    explicit FreshFiles(const fs::path& profile) : root(profile / "input") {
        ensure(fs::create_directory(root), "Fresh input directory");
    }
    fs::path copy(const fs::path& source) {
        auto target = root / source.filename();
        COPYFILE2_EXTENDED_PARAMETERS parameters{sizeof(parameters)};
        parameters.dwCopyFlags = COPY_FILE_FAIL_IF_EXISTS | COPY_FILE_NO_BUFFERING;
        auto hr = CopyFile2(source.c_str(), target.c_str(), &parameters);
        if (FAILED(hr)) {
            printf("CopyFile2 HRESULT 0x%08lx\n", hr);
            throw std::runtime_error("Unbuffered fixture copy failed");
        }
        // Read attributes only. Do not hash or pre-open the image before timing.
        HANDLE file = CreateFileW(target.c_str(), FILE_READ_ATTRIBUTES,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        ensure(file != INVALID_HANDLE_VALUE, "Read new file identity");
        BY_HANDLE_FILE_INFORMATION info{};
        auto ok = GetFileInformationByHandle(file, &info);
        CloseHandle(file);
        uint64_t id = (uint64_t(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
        ensure(ok && id && seen.insert(id).second, "Duplicate or missing test file identity");
        return target;
    }
    void verify(const fs::path& source) {
        auto target = root / source.filename();
        {
            std::ifstream a(source, std::ios::binary), b(target, std::ios::binary);
            ensure(a && b && fs::file_size(target) == fs::file_size(source), "Copied file sizes");
            std::vector<char> original(65536), tested(65536);
            do {
                a.read(original.data(), original.size());
                b.read(tested.data(), tested.size());
                ensure(a.gcount() == b.gcount() &&
                           std::equal(original.begin(), original.begin() + a.gcount(), tested.begin()),
                       "File contents changed during launch");
            } while (a && b);
            ensure(a.eof() && b.eof(), "Incomplete post-launch comparison");
        }
        ensure(fs::remove(target), "Delete verified test copy");
    }
    void begin() {
        auto state = root.parent_path() / (L"settings-" + std::to_wstring(++sample));
        ensure(fs::create_directory(state) && SetEnvironmentVariableW(L"LOCALAPPDATA", state.c_str()),
               "Fresh viewer profile");
    }
};
void measureStartup(const char* name, int n, FreshFiles* fresh = nullptr) {
    std::string label = name;
    auto path = pathOf(std::wstring(label.begin(), label.end()));
    if (!fresh && n >= 30) {
        Viewer warmup(path);
    }
    std::vector<double> times;
    for (int run = 1; run <= n; ++run) {
        fs::path program = exe, document = path, dll = program.parent_path() / "pdfium.dll";
        if (fresh) {
            fresh->begin();
            program = fresh->copy(program);
            fresh->copy(dll);
            if (!document.empty())
                document = fresh->copy(document);
        }
        Viewer v(document.wstring(), nullptr, program.wstring());
        auto m = v.stats();
        times.push_back(v.readyMs);
        fprintf(startup, "%s,%d,%.4f,%zu,%zu,%zu,%zu\n", *name ? name : "empty", run, v.readyMs,
                m.PrivateUsage, m.WorkingSetSize, m.PeakPagefileUsage, m.PeakWorkingSetSize);
        if (fresh) {
            v.close();
            ensure(!failedExit, "Fresh-file viewer shutdown");
            fresh->verify(exe);
            fresh->verify(dll);
            if (!path.empty())
                fresh->verify(path);
        }
    }
    fflush(startup);
    std::sort(times.begin(), times.end());
    if (n == 1) {
        printf("%-6s 1 launch, %.2f ms\n", *name ? name : "empty", times.front());
        return;
    }
    printf("%-6s %d launches, median %.2f ms, p95 %.2f ms\n", *name ? name : "empty", n,
           times[(n + 1) / 2 - 1], times[(95 * n + 99) / 100 - 1]);
}
void record(const char* name, Viewer& v, double cpu = -1) {
    auto m = v.stats();
    fprintf(memory, "%s,%zu,%zu,%zu,%zu,%.6f\n", name, m.PrivateUsage, m.WorkingSetSize, m.PeakPagefileUsage,
            m.PeakWorkingSetSize, cpu);
    fflush(memory);
    printf("%s private %.2f MiB, working %.2f MiB, peak private %.2f MiB", name, m.PrivateUsage / 1048576.,
           m.WorkingSetSize / 1048576., m.PeakPagefileUsage / 1048576.);
    if (cpu >= 0)
        printf(", idle %.4f%%", cpu);
    puts("");
}
void idle(Viewer& v, const char* name) {
    auto cpu = v.cpuMs();
    auto start = Clock::now();
    Sleep(30000);
    double load = (v.cpuMs() - cpu) * 100. / since(start);
    record(name, v, load);
}
void checkWindows() {
    // Only enumerate windows created by this run, on its own private desktop.
    if (!separateDesktop)
        return;
    Viewer v(pathOf(L"o02"));
    v.action(C_NEXT);
    ensure(v.field(UI_PAGE) == L"2", "Original window didn't advance");
    v.action(C_NEW);
    struct Check {
        HWND first, second;
        DWORD pid;
    } check{v.window};
    auto start = Clock::now();
    while (!check.second && since(start) < 5000) {
        EnumWindows(
            [](HWND h, LPARAM p) -> BOOL {
                auto& state = *reinterpret_cast<Check*>(p);
                if (h == state.first)
                    return TRUE;
                wchar_t type[70]{};
                GetClassNameW(h, type, 70);
                if (wcscmp(type, L"LightweightPDFViewer.Window.1") || !GetDlgItem(h, UI_OPEN))
                    return TRUE;
                state.second = h;
                GetWindowThreadProcessId(h, &state.pid);
                return FALSE;
            },
            LPARAM(&check));
        Sleep(10);
    }
    ensure(check.second && check.pid != v.id, "New Window did not create an independent process");
    auto second = OpenProcess(SYNCHRONIZE, FALSE, check.pid);
    ensure(second != nullptr, "Could not observe the second process");
    bool empty = text(GetDlgItem(check.second, UI_POSITION)).empty() &&
                 text(GetDlgItem(check.second, UI_PAGE)) == L"0";
    PostMessageW(check.second, WM_CLOSE, 0, 0);
    bool ended = WaitForSingleObject(second, 6000) == WAIT_OBJECT_0;
    CloseHandle(second);
    ensure(empty && ended && v.field(UI_PAGE) == L"2",
           "Second window changed original session or did not exit");
    puts("PASS New Window, independent process, no automatic restore, graceful exit");
}
void reading(bool sidebar, bool withIdle) {
    Viewer v(pathOf(L"o07"));
    if (sidebar)
        v.action(C_PAGES);
    Sleep(220);
    auto scenario = sidebar ? "with-sidebar" : "ordinary";
    for (int page = 1; page <= 20; ++page) {
        if (page != 1)
            v.action(C_NEXT, scenario);
        Sleep(30);
        v.waitReady();
        ensure(v.field(UI_PAGE) == std::to_wstring(page), "Unexpected page number during reading");
    }
    v.action(C_PLUS, scenario);
    Sleep(100);
    v.waitReady();
    v.action(C_MINUS, scenario);
    Sleep(100);
    v.waitReady();
    v.action(C_FIND, scenario);
    v.send(WM_SETTEXT, 0, LPARAM(L"Observation 0010"), GetDlgItem(v.window, UI_FIND));
    v.action(C_NEXT_MATCH, scenario);
    Sleep(80);
    v.waitReady();
    ensure(v.field(UI_PAGE) == L"10" && v.field(UI_FIND_STATE) == L"Wrapped to start",
           "Search did not wrap from 20 to page 10");
    Sleep(5000);
    record(scenario, v);
    if (withIdle)
        idle(v, "settled-reading");
}
void navigation() {
    auto timing = _wfopen((fs::path(prefix) / L"navigation.csv").c_str(), L"wb");
    ensure(timing != nullptr, "Unable to create navigation log");
    struct Guard {
        FILE* file;
        ~Guard() { fclose(file); }
    } close{timing};
    fprintf(timing, "sidebar,run,page,command_ms,repaint_ms\n");
    auto path = pathOf(L"o07");
    for (int run = 1; run <= 30; ++run) {
        for (bool panel : {true, false}) {
            Viewer v(path);
            if (panel)
                v.action(C_PAGES);
            Sleep(220);
            v.waitReady();
            for (int page = 2; page <= 9; ++page) {
                auto command = v.send(WM_COMMAND, C_NEXT, 0);
                auto before = Clock::now();
                RedrawWindow(v.window, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
                auto repaint = since(before);
                fprintf(timing, "%d,%d,%d,%.5f,%.5f\n", int(panel), run, page, command, repaint);
                Sleep(30);
                v.waitReady();
                ensure(v.field(UI_PAGE) == std::to_wstring(page), "Navigation did not reach requested page");
            }
            fflush(timing);
        }
    }
    puts("PASS 30 paired traversals with and without thumbnails");
}
void stress(const char* name) {
    std::string label = name;
    Viewer v(pathOf(std::wstring(label.begin(), label.end())));
    v.action(C_PAGES);
    Sleep(250);
    v.action(C_LAST, name);
    Sleep(260);
    v.waitReady();
    v.action(C_WIDTH, name);
    Sleep(220);
    v.waitReady();
    v.action(C_CW, name);
    Sleep(220);
    v.waitReady();
    v.action(C_FIRST, name);
    Sleep(150);
    v.waitReady();
    if (label == "s02") {
        v.action(C_FIT, name);
        for (int i = 1; i < 31; ++i) {
            v.action(C_NEXT, name);
            Sleep(45);
            v.waitReady();
        }
        ensure(v.field(UI_PAGE) == L"31", "Scan traversal did not reach the final sheet");
    }
    if (label == "s03") {
        v.action(C_ACTUAL, name);
        for (int i = 0; i < 10; ++i)
            v.action(C_PLUS, name);
        Sleep(300);
        v.waitReady();
        ensure(v.field(UI_ZOOM) == L"800%", "High zoom did not reach 800%");
    }
    if (label == "s01") {
        v.action(C_FIND);
        v.send(WM_SETTEXT, 0, LPARAM(L"End of trail"), GetDlgItem(v.window, UI_FIND));
        v.action(C_NEXT_MATCH, name);
        auto start = Clock::now();
        while (v.field(UI_FIND_STATE).starts_with(L"Searching")) {
            auto ms = v.send(WM_NULL, 0, 0);
            fprintf(latency, "long-search,0,%.5f\n", ms);
            ensure(since(start) < 60000, "Long document search timed out");
            Sleep(10);
        }
        ensure(v.field(UI_PAGE) == L"2000", "Long document search failed");
    }
    Sleep(500);
    record(name, v);
}
} // namespace
int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    bool full = argc >= 2 && !wcscmp(argv[1], L"full");
    bool quick = argc >= 2 && !wcscmp(argv[1], L"quick");
    bool nav = argc >= 2 && !wcscmp(argv[1], L"navigation");
    bool access = argc >= 2 && !wcscmp(argv[1], L"access");
    bool shell = argc >= 2 && !wcscmp(argv[1], L"shell");
    bool explorer = argc >= 2 && !wcscmp(argv[1], L"explorer");
    bool single = argc >= 2 && !wcscmp(argv[1], L"single");
    std::string sample;
    if (single) {
        if (argc == 4) {
            for (int i = 0; i <= 10; ++i) {
                auto label = !i ? L"empty" : std::wstring(L"o") + (i < 10 ? L"0" : L"") + std::to_wstring(i);
                if (label == argv[3])
                    sample.assign(label.begin(), label.end());
            }
        }
        if (sample.empty()) {
            fputs("Usage: bench.exe single <viewer path> <empty|o01..o10>\n", stderr);
            return 2;
        }
    }
    bool pilot = argc >= 2 && !wcscmp(argv[1], L"fresh-smoke");
    bool fresh = pilot || (argc >= 2 && !wcscmp(argv[1], L"fresh"));
    auto folder = fs::absolute(full       ? ".build/bench"
                               : access   ? ".build/bench-access"
                               : shell    ? ".build/bench-shell"
                               : explorer ? ".build/bench-explorer"
                               : single   ? ".build/bench-single"
                               : pilot    ? ".build/bench-fresh-trial"
                               : fresh    ? ".build/bench-fresh"
                               : nav      ? ".build/bench-navigation"
                                          : ".build/bench-trial");
    exe = fs::absolute(argc >= 3 ? fs::path(argv[2]) : fs::path(L"dist/PDFViewer.exe"));
    prefix = folder.wstring();
    auto profile = folder / (L"profile-" + std::to_wstring(GetTickCount64()) + L"-" +
                             std::to_wstring(GetCurrentProcessId()));
    if (!fs::create_directories(profile) || !SetEnvironmentVariableW(L"LOCALAPPDATA", profile.c_str())) {
        fputs("Could not create a new isolated viewer profile.\n", stderr);
        return 2;
    }
    startup = _wfopen((folder / L"startup.csv").c_str(), L"wb");
    memory = _wfopen((folder / L"memory.csv").c_str(), L"wb");
    latency = _wfopen((folder / L"response.csv").c_str(), L"wb");
    if (!startup || !memory || !latency)
        return 2;
    fprintf(startup, "sample,run,milliseconds,private,working,peak_private,peak_working\n");
    fprintf(memory, "sample,private,working,peak_private,peak_working,idle_percent\n");
    fprintf(latency, "sample,command,milliseconds\n");
    HDESK original = GetThreadDesktop(GetCurrentThreadId());
    desktopName = L"PDFViewer-Test-" + std::to_wstring(GetCurrentProcessId());
    // ShellExecuteEx chooses the interactive shell desktop. Keep that test
    // window hidden and identify it exclusively by the returned process ID.
    HDESK desktop = shell || explorer
                        ? nullptr
                        : CreateDesktopW(desktopName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    separateDesktop = desktop && SetThreadDesktop(desktop);
    printf("GUI measurement on %s, %dx%d, system DPI %u\n",
           separateDesktop ? "private Win32 desktop" : "hidden window", GetSystemMetrics(SM_CXSCREEN),
           GetSystemMetrics(SM_CYSCREEN), GetDpiForSystem());
    int status = 0;
    try {
        if (single) {
            // No warm-up, viewer or PDF reads before the timed launch. The
            // reference script records reboots and verifies input hashes after exit.
            ensure(separateDesktop, "Single launches need the private desktop");
            measureStartup(sample == "empty" ? "" : sample.c_str(), 1);
        } else if (explorer) {
            auto dir = profile / "Show in Folder";
            ensure(fs::create_directory(dir), "New folder for Explorer");
            fs::path source = pathOf(L"o02"), test = dir / source.filename();
            ensure(fs::copy_file(source, test), "Copy Explorer test document");
            ensure(fs::copy_file(pathOf(L"o01"), dir / "other.pdf"), "Copy second test document");
            Viewer sample(test.wstring());
            sample.waitReady();
            verifyExplorer(sample.window, test.wstring());
        } else if (shell) {
            shellOpen(profile);
        } else if (access) {
            ensure(separateDesktop, "Accessibility checks need an isolated desktop");
            Viewer reading(pathOf(L"m04"));
            reading.waitReady();
            verifyAccessibility(reading.window);
        } else if (nav)
            navigation();
        else {
            std::unique_ptr<FreshFiles> files;
            if (fresh) {
                ensure(separateDesktop, "Fresh-file measurements need the private desktop");
                files = std::make_unique<FreshFiles>(profile);
                puts("Unbuffered new copies. No system reboot, prefetch control or global OS cache reset.");
            }
            for (int i = 0; i <= (full || (fresh && !pilot) ? 10 : 1); ++i) {
                char label[5]{};
                if (i)
                    snprintf(label, 5, "o%02d", i);
                measureStartup(label, full ? 30 : fresh && !pilot ? 20 : 2, files.get());
            }
            if (files)
                printf("Verified %zu unique file identities and byte-exact contents after %d launches\n",
                       files->seen.size(), files->sample);
        }
        if (full || quick) {
            checkWindows();
            {
                Viewer blank(L"");
                Sleep(1000);
                if (full)
                    idle(blank, "empty");
                else
                    record("empty", blank);
            }
            reading(false, full);
            reading(true, false);
            for (auto sample : {"s01", "s02", "s03", "s04", "s05", "s06"})
                stress(sample);
        }
    } catch (std::exception& e) {
        fprintf(stderr, "FAIL %s\n", e.what());
        status = 1;
    }
    fclose(startup);
    fclose(memory);
    fclose(latency);
    if (separateDesktop)
        SetThreadDesktop(original);
    if (desktop)
        CloseDesktop(desktop);
    if (!status && !failedExit)
        puts("PASS all observed viewer processes closed cleanly");
    return failedExit ? 1 : status;
}
