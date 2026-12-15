#include "ui.h"
#include <shlobj.h>
#include <dwmapi.h>

namespace {
using namespace pdf;
LRESULT CALLBACK frameProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    auto app = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    try {
        if (msg == WM_NCCREATE) {
            auto out =
                static_cast<std::unique_ptr<Window>*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            *out = std::make_unique<Window>(hwnd);
            app = out->get();
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(app));
        }
        if (app)
            return app->handle(msg, w, l);
    } catch (const Problem& err) {
        if (!err.canceled)
            alert(hwnd, err.message);
    } catch (const std::bad_alloc&) {
        alert(hwnd, L"Windows could not allocate enough memory. Close other documents and try again.");
    } catch (...) {
        alert(hwnd, L"Unable to complete this operation.");
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

int run(HINSTANCE instance, int show) {
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&controls);
    WNDCLASSEXW cls{sizeof(cls)};
    cls.lpfnWndProc = frameProc;
    cls.hInstance = instance;
    cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(APP_ICON));
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.lpszMenuName = MAKEINTRESOURCEW(APP_MENU);
    cls.lpszClassName = frameClass;
    cls.hIconSm = HICON(LoadImageW(instance, MAKEINTRESOURCEW(APP_ICON), IMAGE_ICON, 16, 16, LR_SHARED));
    if (!RegisterClassExW(&cls))
        return 1;
    auto settings = Preferences().load();
    RECT bounds = settings.bounds;
    int w = bounds.right - bounds.left, h = bounds.bottom - bounds.top;
    if (w < 320 || h < 220 || w > 32767 || h > 32767 || !MonitorFromRect(&bounds, MONITOR_DEFAULTTONULL)) {
        RECT area{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
        w = std::min<int>(MulDiv(1130, GetDpiForSystem(), 96), int((area.right - area.left) * .92));
        h = std::min<int>(MulDiv(875, GetDpiForSystem(), 96), int((area.bottom - area.top) * .92));
        bounds.left = area.left + (area.right - area.left - w) / 2;
        bounds.top = area.top + (area.bottom - area.top - h) / 2;
    } else {
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromRect(&bounds, MONITOR_DEFAULTTONEAREST), &monitor);
        auto a = monitor.rcWork;
        w = std::min<int>(w, a.right - a.left);
        h = std::min<int>(h, a.bottom - a.top);
        bounds.left = std::clamp(bounds.left, a.left, a.right - w);
        bounds.top = std::clamp(bounds.top, a.top, a.bottom - h);
    }
    std::unique_ptr<Window> window;
    HWND frame =
        CreateWindowExW(WS_EX_ACCEPTFILES, frameClass, APP_NAME, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                        bounds.left, bounds.top, w, h, nullptr, nullptr, instance, &window);
    if (!frame)
        return 2;
    ShowWindow(frame, show == SW_SHOWNORMAL && settings.maximized ? SW_SHOWMAXIMIZED : show);
    UpdateWindow(frame);
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        if (argc > 2)
            alert(frame, L"Open one PDF per window. Use Ctrl+N for another window.");
        else
            window->initial(argc == 2 ? argv[1] : L"");
        LocalFree(argv);
    }
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (window->keyboard(msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return int(msg.wParam);
}
} // namespace
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    if (FAILED(OleInitialize(nullptr)))
        return 1;
    int result = 1;
    try {
        result = run(instance, show);
    } catch (...) {
        MessageBoxW(nullptr, L"Unable to start the viewer.", APP_NAME, MB_ICONERROR);
    }
    OleUninitialize();
    return result;
}
