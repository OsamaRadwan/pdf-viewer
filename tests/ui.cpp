// Runs the same window, controls, worker, storage and drawing objects as the
// release executable. The private profile and generated fixture paths are local.
#include "ui.h"
#include <psapi.h>
#include <shlobj.h>
#include <dlgs.h>
#include <dwmapi.h>
#include <cstdio>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <array>
#include <cmath>
#include <functional>
namespace fs = std::filesystem;
using namespace std::chrono;

namespace pdf {
#define VERIFY(x)                                                                                            \
    do {                                                                                                     \
        if (!(x))                                                                                            \
            throw std::runtime_error(#x " failed at line " + std::to_string(__LINE__));                      \
    } while (false)
namespace {
std::unique_ptr<Window> app;
HWND frame;
std::wstring folder;
std::function<void(HWND)> inDialog;
int dialogs = 0;
bool unexpected = false;
bool privateClipboard = false;
std::optional<steady_clock::time_point> tabPosted;
double tabTime{};
std::wstring isolatedText() {
    VERIFY(privateClipboard);
    VERIFY(OpenClipboard(frame));
    auto h = GetClipboardData(CF_UNICODETEXT);
    auto p = static_cast<const wchar_t*>(GlobalLock(h));
    std::wstring out = p ? p : L"";
    if (p)
        GlobalUnlock(h);
    CloseClipboard();
    return out;
}
std::wstring accessible(HWND h, LONG id = CHILDID_SELF, DWORD object = OBJID_CLIENT) {
    IAccessible* obj{};
    VERIFY(SUCCEEDED(AccessibleObjectFromWindow(h, object, IID_IAccessible, reinterpret_cast<void**>(&obj))));
    VARIANT child{};
    child.vt = VT_I4;
    child.lVal = id;
    BSTR value{};
    obj->get_accName(child, &value);
    std::wstring name = value ? value : L"";
    SysFreeString(value);
    obj->Release();
    return name;
}
long long privateBytes() {
    PROCESS_MEMORY_COUNTERS_EX m{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m));
    return m.PrivateUsage;
}
DWORD handles() {
    DWORD n{};
    GetProcessHandleCount(GetCurrentProcess(), &n);
    return n;
}
std::wstring fixture(const wchar_t* name) {
    return folder + L"\\" + name;
}
LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE)
        app = std::make_unique<Window>(h);
    if (!app)
        return DefWindowProcW(h, m, w, l);
    try {
        auto result = app->handle(m, w, l);
        if (m == WM_GETMINMAXINFO)
            reinterpret_cast<MINMAXINFO*>(l)->ptMaxTrackSize = {8192, 8192};
        return result;
    } catch (Problem& e) {
        fwprintf(stderr, L"UI error %ls\n", e.message.c_str());
        unexpected = true;
        return 0;
    } catch (...) {
        unexpected = true;
        return 0;
    }
}
std::vector<uint32_t> saveDC(HDC dc, HBITMAP bitmap, int w, int h, const std::wstring& file) {
    BITMAPINFO info{};
    auto& header = info.bmiHeader;
    header.biSize = sizeof(header);
    header.biWidth = w;
    header.biHeight = -h;
    header.biPlanes = 1;
    header.biBitCount = 32;
    std::vector<uint32_t> pixels(size_t(w) * h);
    VERIFY(GetDIBits(dc, bitmap, 0, h, pixels.data(), &info, DIB_RGB_COLORS));
    BITMAPFILEHEADER head{0x4d42};
    head.bfOffBits = sizeof(head) + sizeof(header);
    head.bfSize = DWORD(head.bfOffBits + pixels.size() * 4);
    auto f = _wfopen(file.c_str(), L"wb");
    VERIFY(f);
    fwrite(&head, sizeof(head), 1, f);
    fwrite(&header, sizeof(header), 1, f);
    fwrite(pixels.data(), 4, pixels.size(), f);
    fclose(f);
    return pixels;
}
std::vector<uint32_t> screenshot(HWND h, const std::wstring& name, bool nonclient = false) {
    RECT r{};
    GetClientRect(h, &r);
    if (nonclient) {
        GetWindowRect(h, &r);
        OffsetRect(&r, -r.left, -r.top);
    }
    int w = r.right, ht = r.bottom;
    auto screen = GetDC(h);
    auto dc = CreateCompatibleDC(screen);
    auto bitmap = CreateCompatibleBitmap(screen, w, ht);
    auto old = SelectObject(dc, bitmap);
    FillRect(dc, &r, HBRUSH(GetStockObject(WHITE_BRUSH)));
    if (nonclient)
        PrintWindow(h, dc, 0);
    else {
        SendMessageW(h, WM_ERASEBKGND, WPARAM(dc), 0);
        SendMessageW(h, WM_PRINTCLIENT, WPARAM(dc), PRF_CLIENT | PRF_ERASEBKGND);
    }
    for (auto child = nonclient ? nullptr : GetWindow(h, GW_CHILD); child;
         child = GetWindow(child, GW_HWNDNEXT)) {
        if (!(GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE))
            continue;
        RECT rect{};
        GetWindowRect(child, &rect);
        MapWindowPoints(nullptr, h, reinterpret_cast<POINT*>(&rect), 2);
        int save = SaveDC(dc);
        IntersectClipRect(dc, rect.left, rect.top, rect.right, rect.bottom);
        SetViewportOrgEx(dc, rect.left, rect.top, nullptr);
        SendMessageW(child, WM_PRINT, WPARAM(dc), PRF_ERASEBKGND | PRF_NONCLIENT | PRF_CLIENT | PRF_CHILDREN);
        RestoreDC(dc, save);
    }
    SelectObject(dc, old);
    auto pixels = saveDC(dc, bitmap, w, ht, L".build\\ui-" + name + L".bmp");
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(h, screen);
    return pixels;
}
double contrastRatio(COLORREF a, COLORREF b) {
    auto lum = [](COLORREF c) {
        auto channel = [](BYTE n) {
            double v = n / 255.;
            return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4);
        };
        return .2126 * channel(GetRValue(c)) + .7152 * channel(GetGValue(c)) + .0722 * channel(GetBValue(c));
    };
    double x = lum(a) + .05, y = lum(b) + .05;
    return std::max(x, y) / std::min(x, y);
}
HMENU observedMenu{};
std::wstring captureMenu;
void CALLBACK menuTimer(HWND, UINT, UINT_PTR id, DWORD) {
    KillTimer(nullptr, id);
    HWND menu = FindWindowW(L"#32768", nullptr);
    if (menu && GetWindowThreadProcessId(menu, nullptr) == GetCurrentThreadId()) {
        observedMenu = HMENU(SendMessageW(menu, MN_GETHMENU, 0, 0));
        try {
            if (!captureMenu.empty())
                screenshot(menu, captureMenu, true);
        } catch (...) {
            unexpected = true;
        }
    }
    EndMenu();
}
void CALLBACK dialogTimer(HWND, UINT, UINT_PTR, DWORD) {
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND h, LPARAM) -> BOOL {
            wchar_t klass[64]{};
            GetClassNameW(h, klass, 64);
            if (wcscmp(klass, L"#32770") != 0 || !IsWindowEnabled(h))
                return TRUE;
            ++dialogs;
            if (inDialog) {
                try {
                    inDialog(h);
                } catch (const std::exception& e) {
                    fprintf(stderr, "Dialog test: %s\n", e.what());
                    unexpected = true;
                    PostMessageW(h, WM_CLOSE, 0, 0);
                } catch (...) {
                    unexpected = true;
                    PostMessageW(h, WM_CLOSE, 0, 0);
                }
            } else {
                fprintf(stderr, "Unexpected modal dialog\n");
                unexpected = true;
                PostMessageW(h, WM_CLOSE, 0, 0);
            }
            return FALSE;
        },
        0);
}
void drop(const std::wstring& path) {
    auto mem =
        GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + (path.size() + 2) * sizeof(wchar_t));
    auto body = static_cast<DROPFILES*>(GlobalLock(mem));
    body->pFiles = sizeof(DROPFILES);
    body->fWide = TRUE;
    memcpy(body + 1, path.c_str(), path.size() * sizeof(wchar_t));
    GlobalUnlock(mem);
    SendMessageW(frame, WM_DROPFILES, WPARAM(mem), 0);
}
void cmd(int id) {
    SendMessageW(frame, WM_COMMAND, id, 0);
}
void dispatch() {
    MSG msg{};
    int n = 0;
    while (n++ < 100 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT)
            break;
        bool handled = app->keyboard(msg);
        if (tabPosted && msg.message == WM_KEYDOWN && msg.wParam == VK_TAB) {
            VERIFY(handled && GetFocus() != nullptr);
            // Include the synchronous focus repaint. This is a queue-to-paint
            // measurement and does not include display scanout.
            RedrawWindow(GetFocus(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            tabTime = duration<double, std::milli>(steady_clock::now() - *tabPosted).count();
            tabPosted.reset();
        }
        if (!handled) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    VERIFY(!unexpected);
}
void waitUntil(std::function<bool()> predicate, int ms = 10000) {
    auto limit = GetTickCount64() + ms;
    do {
        dispatch();
        if (predicate())
            return;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    } while (GetTickCount64() < limit);
    throw std::runtime_error("UI timed out");
}
} // namespace
struct UiTest {
    Window& a;
    void settled(int ms = 15000) {
        try {
            waitUntil(
                [&] {
                    return !a.engine.active() && a.pending.size() == 0 && !a.io.active() && !a.moving &&
                           !a.find.active && !a.renderPending && a.phase != Phase::Opening &&
                           a.phase != Phase::Closing;
                },
                ms);
        } catch (...) {
            fprintf(stderr, "phase=%d active=%d kind=%d moving=%d pending=%d render=%d search=%d\n",
                    int(a.phase), a.engine.active(), int(a.running), a.moving, a.pending.size(),
                    a.renderPending, a.find.active);
            throw;
        }
        VERIFY(a.pages.size() <= pageBudget && a.thumbs.size() <= thumbBudget && a.pending.size() <= maxJobs);
    }
    void open(const wchar_t* filename, int count) {
        drop(fixture(filename));
        settled();
        VERIFY(a.ready() && a.doc.pages == count && nameOf(a.doc.source->path) == filename);
        VERIFY(a.pages.size() > 0 && a.badPages.empty());
    }
    bool key(int vk, bool ctrl = false, bool shift = false, bool alt = false) {
        BYTE original[256]{}, state[256]{};
        VERIFY(GetKeyboardState(original));
        state[VK_CONTROL] = ctrl ? 128 : 0;
        state[VK_SHIFT] = shift ? 128 : 0;
        state[VK_MENU] = alt ? 128 : 0;
        // SetKeyboardState affects this GUI thread's input queue only.
        VERIFY(SetKeyboardState(state));
        MSG msg{GetFocus(), alt ? UINT(WM_SYSKEYDOWN) : UINT(WM_KEYDOWN), WPARAM(vk), 0};
        bool handled = a.keyboard(msg);
        VERIFY(SetKeyboardState(original));
        return handled;
    }
    void editing() {
        ShowWindow(frame, SW_SHOWNORMAL);
        SetWindowPos(frame, nullptr, 0, 0, 1220, 887, SWP_NOZORDER);
        open(L"o01.pdf", 1);
        cmd(C_SINGLE);
        cmd(C_FIT);
        VERIFY(key('E', true));
        settled();
        VERIFY(a.editor.active && a.editor.objectsPage == 0 && !a.editor.objects.empty());
        VERIFY(key(VK_F6) && a.editor.selected.valid());
        int firstIndex = a.editor.selected.index;
        VERIFY(key(VK_F6) && a.editor.selected.index != firstIndex);
        VERIFY(key(VK_F6, false, true) && a.editor.selected.index == firstIndex);
        VERIFY(!IsWindowEnabled(a.item(C_DELETE_PAGE)) && !IsWindowEnabled(a.item(C_UNDO)));
        auto send = [&](UINT msg, double u, double v) {
            auto position = a.layout.frame(a.layout.page).device({u, v}, a.layout.opts.rotation);
            SendMessageW(a.canvas, msg, msg == WM_LBUTTONUP ? 0 : MK_LBUTTON,
                         MAKELPARAM(int(std::round(position.x)), int(std::round(position.y))));
        };
        auto drag = [&](double x, double y, double x1, double y1) {
            send(WM_LBUTTONDOWN, x, y);
            send(WM_MOUSEMOVE, x1, y1);
            send(WM_LBUTTONUP, x1, y1);
            settled();
        };
        auto checkCount = [&](size_t count) {
            settled();
            VERIFY(a.editor.past.size() == count && !a.editor.busy() && a.ready());
        };
        auto answer = [&](const wchar_t* title, int id) {
            inDialog = [=](HWND h) {
                VERIFY(controlText(h) == title);
                PostMessageW(h, WM_COMMAND, id, 0);
            };
        };
        drag(.24, .153, .24, .153);
        VERIFY(a.editor.selected.valid() && !a.editor.selected.image);
        VERIFY(IsWindowEnabled(a.item(C_REWRITE)));
        a.refreshTheme(ThemeMode::Dark);
        screenshot(frame, L"edit-dark");
        bool edited = false;
        inDialog = [&](HWND h) {
            VERIFY(controlText(h) == L"Edit text");
            VERIFY(controlText(GetDlgItem(h, UI_VALUE)) == L"A walk among trees");
            VERIFY(controlText(GetDlgItem(h, UI_POINTS)) == L"36");
            SetDlgItemTextW(h, UI_VALUE, L"City trees in winter");
            screenshot(h, L"edit-dialog");
            edited = true;
            PostMessageW(h, WM_COMMAND, IDOK, 0);
        };
        VERIFY(key(VK_RETURN));
        checkCount(1);
        inDialog = {};
        VERIFY(edited && a.editor.dirty() && controlText(frame).starts_with(L"* "));
        auto first = a.gen.document;
        VERIFY(key('Z', true));
        checkCount(0);
        VERIFY(!a.editor.dirty() && a.gen.document != first && a.editor.future.size() == 1);
        VERIFY(key('Y', true));
        checkCount(1);
        VERIFY(a.editor.dirty() && a.editor.future.empty());
        answer(L"Edit text", IDCANCEL);
        send(WM_LBUTTONDBLCLK, .24, .153);
        send(WM_LBUTTONUP, .24, .153);
        checkCount(1);
        inDialog = {};
        cmd(C_ADD_TEXT);
        inDialog = [](HWND h) {
            VERIFY(controlText(h) == L"Add text");
            SetDlgItemTextW(h, UI_VALUE, L"Field visit approved");
            SetDlgItemTextW(h, UI_POINTS, L"17");
            SendDlgItemMessageW(h, UI_FONT, CB_SETCURSEL, 1, 0);
            PostMessageW(h, WM_COMMAND, IDOK, 0);
        };
        drag(.32, .825, .32, .825);
        inDialog = {};
        checkCount(2);
        cmd(C_HIGHLIGHT);
        drag(.082, .51, .456, .545);
        checkCount(3);
        cmd(C_INK);
        inDialog = [](HWND h) {
            VERIFY(controlText(h) == L"Drawing style");
            SetDlgItemTextW(h, UI_POINTS, L"3.5");
            PostMessageW(h, WM_COMMAND, IDOK, 0);
        };
        cmd(C_STYLE);
        inDialog = {};
        VERIFY(a.editor.width == 3.5f);
        send(WM_LBUTTONDOWN, .675, .81);
        send(WM_MOUSEMOVE, .69, .84);
        VERIFY(key(VK_ESCAPE));
        send(WM_LBUTTONUP, .73, .78);
        checkCount(3);
        send(WM_LBUTTONDOWN, .675, .81);
        send(WM_MOUSEMOVE, .69, .84);
        send(WM_LBUTTONUP, .73, .78);
        checkCount(4);
        a.refreshTheme(ThemeMode::Light);
        screenshot(frame, L"edit-light");
        VERIFY(a.editor.dirty());
        answer(L"Unsaved changes", IDCANCEL);
        cmd(C_RELOAD);
        checkCount(4);
        cmd(C_CLOSE);
        checkCount(4);
        drop(fixture(L"o03.pdf"));
        checkCount(4);
        inDialog = {};
        auto result = fullPath(L".build\\edit-ui.pdf");
        a.saveDraftTo(result);
        checkCount(4);
        VERIFY(!a.editor.dirty() && fs::exists(result) && !controlText(frame).starts_with(L"* "));
        cmd(C_UNDO);
        checkCount(3);
        VERIFY(a.editor.dirty());
        cmd(C_REDO);
        checkCount(4);
        VERIFY(!a.editor.dirty());
        for (int dpi : {96, 120, 144, 192, 288}) {
            RECT bounds{0, 0, MulDiv(535, dpi, 96), MulDiv(438, dpi, 96)};
            SendMessageW(frame, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), LPARAM(&bounds));
            settled();
            if (dpi == 96)
                screenshot(frame, L"edit-narrow");
            RECT client{};
            GetClientRect(frame, &client);
            int previous = 0;
            for (int i = C_PICK; i <= C_SAVE_EDIT; ++i) {
                RECT button{};
                GetWindowRect(a.item(i), &button);
                MapWindowPoints(nullptr, frame, reinterpret_cast<POINT*>(&button), 2);
                VERIFY(IsWindowVisible(a.item(i)) && button.left >= previous && button.right <= client.right);
                VERIFY(button.bottom <= a.top && button.top >= a.barH);
                previous = button.right;
            }
        }
        RECT bounds{0, 0, 1100, 800};
        SendMessageW(frame, WM_DPICHANGED, MAKEWPARAM(96, 96), LPARAM(&bounds));
        settled();
        cmd(C_EDIT);
        VERIFY(!a.editor.active);
        drop(result);
        settled();
        VERIFY(a.ready() && a.editor.past.empty() && !a.editor.dirty());
        cmd(C_FIND);
        SetWindowTextW(a.item(UI_FIND), L"City trees in winter");
        cmd(C_NEXT_MATCH);
        settled();
        VERIFY(a.find.match && a.find.match->page == 0);
        cmd(C_HIDE_FIND);
        puts("PASS edit existing and add text, highlight, ink, cancel stroke, undo/redo, unsaved prompts, "
             "save, reopen, search and 100–300% DPI");
        open(L"m02-mixed-scan.pdf", 2);
        cmd(C_EDIT);
        cmd(C_FIT);
        settled();
        drag(.45, .5, .45, .5);
        VERIFY(a.editor.selected.image);
        screenshot(frame, L"edit-scan");
        drag(.45, .5, .54, .53);
        checkCount(1);
        VERIFY(a.editor.objects.size() == 1 && a.editor.objects.front().image);
        VERIFY(std::abs(a.editor.objects.front().bounds.left - .09) < .01);
        drag(.45, .5, .45, .5);
        VERIFY(a.editor.selected.image && !IsWindowEnabled(a.item(C_REWRITE)));
        VERIFY(key(VK_DELETE));
        checkCount(2);
        VERIFY(a.editor.objects.empty());
        cmd(C_UNDO);
        checkCount(1);
        cmd(C_ROTATE_PAGE);
        checkCount(2);
        VERIFY(a.editor.future.empty() && a.layout.geometry(0).points.w == 792);
        answer(L"Delete page", IDCANCEL);
        cmd(C_DELETE_PAGE);
        checkCount(2);
        answer(L"Delete page", IDYES);
        cmd(C_DELETE_PAGE);
        checkCount(3);
        VERIFY(a.doc.pages == 1 && !IsWindowEnabled(a.item(C_DELETE_PAGE)));
        cmd(C_UNDO);
        checkCount(2);
        VERIFY(a.doc.pages == 2 && a.layout.geometry(0).points.w == 792);
        answer(L"Unsaved changes", IDNO);
        cmd(C_CLOSE);
        settled();
        inDialog = {};
        VERIFY(!a.loaded() && !a.editor.active && !a.editor.dirty());
        puts("PASS scan move/remove, redo branch invalidation, page rotation, delete confirmation, undo "
             "deletion and discard");
        open(L"o01.pdf", 1);
        cmd(C_INK);
        settled();
        for (int i = 0; i < 12; ++i) {
            double x = .125 + i * .035;
            send(WM_LBUTTONDOWN, x, .79);
            send(WM_MOUSEMOVE, x + .01, .85);
            send(WM_LBUTTONUP, x + .02, .79);
        }
        checkCount(12);
        VERIFY(a.editor.pendingMarks.empty());
        cmd(C_UNDO);
        checkCount(11);
        cmd(C_REDO);
        checkCount(12);
        bool canceledPicker = false;
        inDialog = [&](HWND h) {
            canceledPicker = true;
            PostMessageW(h, WM_CLOSE, 0, 0);
        };
        VERIFY(key('S', true));
        checkCount(12);
        VERIFY(canceledPicker && a.editor.dirty());
        bool blocked = false;
        inDialog = [&](HWND h) {
            blocked = controlText(GetDlgItem(h, UI_LABEL)).find(L"cannot be replaced") != std::wstring::npos;
            PostMessageW(h, WM_COMMAND, IDOK, 0);
        };
        a.saveDraftTo(a.doc.source->path, Leave::Close);
        checkCount(12);
        inDialog = {};
        VERIFY(blocked && a.editor.dirty() && a.ready());
        auto saved = fullPath(L".build\\edit-strokes.pdf");
        a.saveDraftTo(saved, Leave::Close);
        settled();
        VERIFY(!a.loaded() && fs::file_size(saved) > 1000);
        puts("PASS 12 rapid strokes, individual undo, Ctrl+S cancellation, failed save keeps draft, "
             "successful save then close");
        // Capture the same live edited page in both palettes at a fixed scale.
        RECT shot{0, 0, 1100, 810};
        SendMessageW(frame, WM_DPICHANGED, MAKEWPARAM(96, 96), LPARAM(&shot));
        open(L"o07.pdf", 20);
        cmd(C_CONTINUOUS);
        cmd(C_PAGES);
        cmd(C_EDIT);
        SetWindowTextW(a.item(UI_ZOOM), L"94%");
        a.commitField(UI_ZOOM);
        a.navigate(2);
        settled();
        auto title = a.layout.frame(2).device({.22, .15}, 0);
        a.mouseMove(title);
        settled();
        inDialog = [](HWND h) {
            VERIFY(controlText(h) == L"Edit text");
            SetDlgItemTextW(h, UI_VALUE, L"City trees in winter");
            PostMessageW(h, WM_COMMAND, IDOK, 0);
        };
        send(WM_LBUTTONDBLCLK, .22, .15);
        send(WM_LBUTTONUP, .22, .15);
        checkCount(1);
        inDialog = {};
        cmd(C_HIGHLIGHT);
        drag(.233, .192, .420, .214);
        cmd(C_INK);
        send(WM_LBUTTONDOWN, .738, .155);
        send(WM_MOUSEMOVE, .756, .17);
        send(WM_LBUTTONUP, .795, .125);
        checkCount(3);
        cmd(C_PICK);
        drag(.22, .15, .22, .15);
        VERIFY(a.editor.selected.valid() && a.editor.selectedPage == 2);
        for (auto mode : {ThemeMode::Dark, ThemeMode::Light}) {
            a.refreshTheme(mode);
            settled();
            screenshot(frame, mode == ThemeMode::Dark ? L"editor" : L"editor-light");
        }
        auto oldLeft = a.editor.selected.bounds.left;
        VERIFY(key(VK_RIGHT, false, true));
        checkCount(4);
        VERIFY(a.editor.selected.valid() &&
               std::abs(a.editor.selected.bounds.left - oldLeft - 10. / 612) < .0001);
        cmd(C_CW);
        settled();
        VERIFY(key(VK_UP));
        checkCount(5);
        VERIFY(a.editor.selected.valid() &&
               std::abs(a.editor.selected.bounds.left - oldLeft - 9. / 612) < .0001);
        puts("PASS F6 object selection and precise keyboard moves under view rotation");
        answer(L"Unsaved changes", IDNO);
        cmd(C_CLOSE);
        settled();
        inDialog = {};
        puts("PASS zoomed page 3 editing with thumbnails, double-click replacement, color mode changes and "
             "retained selection");
    }
    void themes() {
        ShowWindow(frame, SW_SHOWNORMAL);
        auto actual = systemTheme();
        VERIFY(a.colors.dark == (actual == ThemeMode::Dark) &&
               a.colors.contrast == (actual == ThemeMode::Contrast));
        printf("Windows app mode at startup: %s\n", a.colors.dark       ? "dark"
                                                    : a.colors.contrast ? "contrast"
                                                                        : "light");
        VERIFY(TreeView_GetBkColor(a.item(UI_TREE)) == a.colors.surface);
        VERIFY(TreeView_GetTextColor(a.item(UI_TREE)) == a.colors.text);
        open(L"o07.pdf", 20);
        cmd(C_PAGES);
        cmd(C_FIND);
        a.refreshTheme(ThemeMode::Dark);
        auto cue = screenshot(a.item(UI_FIND), L"cue");
        VERIFY(std::count_if(cue.begin(), cue.end(), [](uint32_t p) { return GetGValue(p) >= 150; }) > 20);
        SetWindowTextW(a.item(UI_FIND), L"Observation 0003");
        cmd(C_NEXT_MATCH);
        settled();
        VERIFY(a.find.match && a.layout.page == 2);
        SetFocus(a.item(UI_FIND));
        SendMessageW(GetFocus(), EM_SETSEL, 2, 7);
        auto version = a.gen;
        auto raster = a.pages.entries().front()->pixels.get();
        auto match = a.find.match.get();
        auto width = a.layout.width, height = a.layout.height;
        auto verifyReading = [&] {
            if (!a.gen.accepts(version, true, true))
                fprintf(stderr, "mode %d view %llu -> %llu search %llu -> %llu, canvas %dx%d -> %dx%d\n",
                        int(a.colors.dark), version.view, a.gen.view, version.search, a.gen.search, width,
                        height, a.layout.width, a.layout.height);
            VERIFY(a.ready() && a.gen.accepts(version, true, true));
            VERIFY(a.pages.entries().front()->pixels.get() == raster && a.find.match.get() == match);
            VERIFY(a.layout.page == 2 && a.panel == Panel::Pages && a.findBar);
            VERIFY(GetFocus() == a.item(UI_FIND) &&
                   SendMessageW(GetFocus(), EM_GETSEL, 0, 0) == MAKELONG(2, 7));
            VERIFY(a.colors.paper == RGB(255, 255, 255));
            VERIFY(TreeView_GetBkColor(a.item(UI_TREE)) == a.colors.surface);
            VERIFY(TreeView_GetTextColor(a.item(UI_TREE)) == a.colors.text);
        };
        auto change = [&](ThemeMode mode) {
            a.refreshTheme(mode);
            RedrawWindow(frame, nullptr, nullptr,
                         RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN | RDW_FRAME);
            verifyReading();
            VERIFY(a.colors.dark == (mode == ThemeMode::Dark) &&
                   a.colors.contrast == (mode == ThemeMode::Contrast));
            wchar_t title[32]{};
            MENUITEMINFOW file{sizeof(file), MIIM_FTYPE | MIIM_STRING};
            file.dwTypeData = title;
            file.cch = 32;
            VERIFY(GetMenuItemInfoW(a.menu, 0, TRUE, &file));
            VERIFY(bool(file.fType & MFT_OWNERDRAW) == !a.colors.contrast);
            if (a.colors.contrast)
                VERIFY(std::wstring(title) == L"&File");
        };
        std::vector<uint32_t> page;
        for (auto mode : {ThemeMode::Light, ThemeMode::Dark}) {
            change(mode);
            auto& c = a.colors;
            for (double ratio : {contrastRatio(c.text, c.surface), contrastRatio(c.muted, c.chrome),
                                 contrastRatio(c.muted, c.field), contrastRatio(c.text, c.field),
                                 contrastRatio(c.accent, c.active), contrastRatio(c.onAccent, c.accent),
                                 contrastRatio(c.onAccent, c.accentHover)})
                VERIFY(ratio >= 4.5);
            bool dark = c.dark;
            auto label = dark ? L"dark" : L"light";
            BOOL attr{};
            auto hr = DwmGetWindowAttribute(frame, DWMWA_USE_IMMERSIVE_DARK_MODE, &attr, sizeof(attr));
            if (SUCCEEDED(hr))
                VERIFY(bool(attr) == dark);
            printf("DWM request for %s caption, query result 0x%08lx, dark flag %d\n",
                   dark ? "dark" : "light", hr, attr);
            SendMessageW(a.item(UI_FIND), EM_SETSEL, 0, 0);
            auto pixels = screenshot(frame, label);
            SendMessageW(a.item(UI_FIND), EM_SETSEL, 2, 7);
            RECT bounds{};
            GetClientRect(frame, &bounds);
            POINT offset{};
            MapWindowPoints(a.canvas, frame, &offset, 1);
            auto f = a.layout.frame(a.layout.page);
            std::vector<uint32_t> visible;
            for (int y = std::max(0L, std::lround(f.top));
                 y < std::min<LONG>(a.layout.height, std::lround(f.top) + f.height); ++y) {
                for (int x = std::max(0L, std::lround(f.left));
                     x < std::min<LONG>(a.layout.width, std::lround(f.left) + f.width); ++x) {
                    size_t i = size_t(y + offset.y) * bounds.right + x + offset.x;
                    visible.push_back(pixels.at(i) & 0xffffff);
                }
            }
            VERIFY(visible.size() > 1000);
            VERIFY(std::count_if(visible.begin(), visible.end(), [](uint32_t p) { return p != 0xffffff; }) >
                   1000);
            if (!dark)
                page = std::move(visible);
            else {
                VERIFY(page == visible);
                printf("PASS %zu visible document pixels identical across light and dark including search "
                       "highlight\n",
                       page.size());
            }
            screenshot(frame, std::wstring(label) + L"-frame", true);
            auto name = accessible(frame, 1, OBJID_MENU);
            VERIFY(name == L"File" || name == L"&File");
            if (dark) {
                VERIFY(a.menuStyle.mnemonic(a.menu, L'f') == MAKELRESULT(0, MNC_EXECUTE));
                VERIFY(a.menuStyle.mnemonic(a.menu, L'H') == MAKELRESULT(4, MNC_EXECUTE));
                VERIFY(a.menuStyle.mnemonic(GetSubMenu(a.menu, 0), L'P') == MAKELRESULT(7, MNC_EXECUTE));
                VERIFY(!a.menuStyle.mnemonic(a.menu, L'x'));
            }
            for (int i = 0; i < 5; ++i) {
                observedMenu = nullptr;
                captureMenu = dark && i == 0 ? L"menu" : dark && i == 2 ? L"view-menu" : L"";
                auto timer = SetTimer(nullptr, 0, 110, menuTimer);
                VERIFY(timer);
                SendMessageW(frame, WM_SYSCOMMAND, SC_KEYMENU, L"fevgh"[i]);
                KillTimer(nullptr, timer);
                VERIFY(!unexpected && observedMenu == GetSubMenu(a.menu, i));
                SetFocus(a.item(UI_FIND));
                SendMessageW(GetFocus(), EM_SETSEL, 2, 7);
            }
        }
        change(ThemeMode::Contrast);
        VERIFY(a.colors.text == GetSysColor(COLOR_WINDOWTEXT) &&
               a.colors.surface == GetSysColor(COLOR_WINDOW));
        VERIFY(a.colors.active == GetSysColor(COLOR_HIGHLIGHT) &&
               a.colors.onAccent == GetSysColor(COLOR_HIGHLIGHTTEXT));
        puts("PASS light and dark text contrast, system color fallback, menu names and mnemonics");
        for (UINT msg : {WM_SETTINGCHANGE, WM_THEMECHANGED, WM_SYSCOLORCHANGE}) {
            change(actual == ThemeMode::Dark ? ThemeMode::Light : ThemeMode::Dark);
            SendMessageW(frame, msg, 0, msg == WM_SETTINGCHANGE ? LPARAM(L"ImmersiveColorSet") : 0);
            verifyReading();
            VERIFY(a.colors.dark == (actual == ThemeMode::Dark) &&
                   a.colors.contrast == (actual == ThemeMode::Contrast));
        }
        change(ThemeMode::Dark);
        auto gdi = [] { return GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS); };
        auto before = gdi();
        for (int i = 0; i < 25; ++i) {
            change(ThemeMode::Light);
            change(ThemeMode::Dark);
        }
        printf("50 changes: GDI objects %lu -> %lu\n", before, gdi());
        VERIFY(gdi() <= before + 2);
        cmd(C_HIDE_FIND);
        cmd(C_SELECT);
        settled();
        VERIFY(a.selection.valid());
        auto selected = a.selection.data.get();
        a.refreshTheme(ThemeMode::Light);
        cmd(C_FULLSCREEN);
        a.refreshTheme(ThemeMode::Dark);
        cmd(C_FULLSCREEN);
        settled();
        VERIFY(a.selection.valid() && a.selection.data.get() == selected && !a.full &&
               GetMenu(frame) == a.menu);
        a.refreshTheme(actual);
        cmd(C_CLOSE);
        settled();
        puts("PASS live Windows color notifications, 50 mode changes, cached page, search, selection, focus "
             "and fullscreen");
    }
    void windowsPreferences() {
        if (systemTheme() == ThemeMode::Contrast) {
            puts("SKIP personalization fixture while Windows contrast is active");
            return;
        }
        // Exercise the same registry read and broadcasts as a Windows change.
        // Every write targets a private app hive in the test output directory.
        auto file = fs::absolute(L".build/test-colors-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                                 std::to_wstring(GetTickCount64()) + L".dat");
        VERIFY(!fs::exists(file));
        struct Hive {
            HKEY root{};
            bool redirected{};
            ~Hive() {
                if (redirected)
                    RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
                if (root)
                    RegCloseKey(root);
            }
        };
        auto original = systemTheme();
        {
            Hive hive;
            VERIFY(RegLoadAppKeyW(file.c_str(), &hive.root, KEY_ALL_ACCESS, REG_PROCESS_APPKEY, 0) ==
                   ERROR_SUCCESS);
            VERIFY(RegOverridePredefKey(HKEY_CURRENT_USER, hive.root) == ERROR_SUCCESS);
            hive.redirected = true;
            constexpr wchar_t key[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
            auto set = [&](const wchar_t* name, DWORD value, DWORD type = REG_DWORD) {
                VERIFY(RegSetKeyValueW(hive.root, key, name, type, &value, sizeof(value)) == ERROR_SUCCESS);
            };
            auto broadcast = [](HWND target) {
                SendMessageW(target, WM_SETTINGCHANGE, 0, LPARAM(L"ImmersiveColorSet"));
            };
            broadcast(frame);
            VERIFY(!a.colors.dark);
            set(L"SystemUsesLightTheme", 0);
            set(L"AppsUseLightTheme", 1);
            broadcast(frame);
            VERIFY(!a.colors.dark);
            set(L"SystemUsesLightTheme", 1);
            set(L"AppsUseLightTheme", 0);
            SendMessageW(frame, WM_ENTERMENULOOP, 0, 0);
            broadcast(frame);
            VERIFY(!a.colors.dark && a.themePending);
            SendMessageW(frame, WM_EXITMENULOOP, 0, 0);
            VERIFY(a.colors.dark && !a.themePending);
            inDialog = [&](HWND h) {
                for (auto light : {1u, 0u}) {
                    set(L"AppsUseLightTheme", light);
                    broadcast(frame);
                    broadcast(h);
                    VERIFY(a.colors.dark == !light);
                    BOOL attr{};
                    if (SUCCEEDED(
                            DwmGetWindowAttribute(h, DWMWA_USE_IMMERSIVE_DARK_MODE, &attr, sizeof(attr))))
                        VERIFY(bool(attr) == !light);
                    auto pixels = screenshot(h, light ? L"dialog-light" : L"dialog-dark");
                    VERIFY(light ? GetGValue(pixels[0]) > 170 : GetGValue(pixels[0]) < 70);
                }
                SendMessageW(h, WM_COMMAND, IDCANCEL, 0);
            };
            int n = dialogs;
            cmd(C_PREFS);
            inDialog = {};
            VERIFY(dialogs > n && !unexpected);
            set(L"AppsUseLightTheme", 0, REG_BINARY);
            broadcast(frame);
            VERIFY(!a.colors.dark);
            set(L"AppsUseLightTheme", 7);
            broadcast(frame);
            VERIFY(!a.colors.dark);
        }
        VERIFY(systemTheme() == original);
        fs::remove(file);
        SendMessageW(frame, WM_THEMECHANGED, 0, 0);
        VERIFY(a.colors.dark == (original == ThemeMode::Dark));
        puts("PASS isolated Windows app preference, separate taskbar setting, menu and dialog updates, "
             "missing and invalid settings");
    }
    void monitorMoves() {
        std::vector<HMONITOR> displays;
        VERIFY(EnumDisplayMonitors(
            nullptr, nullptr,
            [](HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL {
                reinterpret_cast<std::vector<HMONITOR>*>(p)->push_back(m);
                return TRUE;
            },
            LPARAM(&displays)));
        VERIFY(!displays.empty());
        auto first = MonitorFromWindow(frame, MONITOR_DEFAULTTONEAREST);
        ShowWindow(frame, SW_SHOWNORMAL);
        open(L"m04-links.pdf", 4);
        cmd(C_FIT);
        cmd(C_OUTLINE);
        cmd(C_SELECT);
        settled();
        VERIFY(a.selection.valid());
        auto* text = a.selection.data.get();
        auto document = a.gen.document;
        std::set<int> seen;
        RECT start{};
        GetWindowRect(frame, &start);
        auto visit = [&](HMONITOR display) {
            MONITORINFO m{sizeof(m)};
            VERIFY(GetMonitorInfoW(display, &m));
            RECT r = m.rcWork;
            VERIFY(SetWindowPos(frame, nullptr, r.left + 24, r.top + 24, 0, 0,
                                SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
            settled();
            VERIFY(MonitorFromWindow(frame, MONITOR_DEFAULTTONEAREST) == display);
            int dpi = int(GetDpiForWindow(frame));
            seen.insert(dpi);
            printf("Display (%ld,%ld) %ld x %ld, window %d DPI, viewport %d x %d\n", m.rcMonitor.left,
                   m.rcMonitor.top, m.rcMonitor.right - m.rcMonitor.left,
                   m.rcMonitor.bottom - m.rcMonitor.top, dpi, a.layout.width, a.layout.height);
            VERIFY(a.dpi == dpi && a.layout.opts.dpi == dpi);
            VERIFY(a.gen.document == document && a.layout.page == 0 && a.panel == Panel::Outline);
            VERIFY(a.selection.valid() && a.selection.data.get() == text);
            RECT client{};
            GetClientRect(a.canvas, &client);
            VERIFY(client.right == a.layout.width && client.bottom == a.layout.height);
            auto f = a.layout.frame(0);
            auto point = f.device({100. / 612, 1. - 150. / 792}, 0);
            a.mouseMove(point);
            settled();
            VERIFY(a.linkAt(0, point) && a.linkAt(0, point)->target.page == 3);
            auto version = a.gen;
            auto verifyMenuHeight = [&] {
                MENUBARINFO bar{sizeof(bar)};
                VERIFY(GetMenuBarInfo(frame, OBJID_MENU, 0, &bar));
                if (!a.colors.contrast)
                    VERIFY(bar.rcBar.bottom - bar.rcBar.top == GetSystemMetricsForDpi(SM_CYMENUSIZE, dpi));
            };
            verifyMenuHeight();
            for (auto mode : {ThemeMode::Light, ThemeMode::Dark, systemTheme()}) {
                a.refreshTheme(mode);
                settled();
                verifyMenuHeight();
            }
            VERIFY(a.gen.accepts(version, true, true));
            screenshot(frame, L"monitor-" + std::to_wstring(dpi), true);
        };
        visit(first);
        for (auto display : displays)
            if (display != first) {
                visit(display);
                visit(first);
            }
        RECT finish{};
        GetWindowRect(frame, &finish);
        VERIFY(std::abs((finish.right - finish.left) - (start.right - start.left)) <= 1);
        VERIFY(std::abs((finish.bottom - finish.top) - (start.bottom - start.top)) <= 1);
        cmd(C_CLOSE);
        settled();
        if (seen.size() < 2)
            puts("SKIP mixed-DPI transition. Two monitors at different scales are required.");
        else
            puts("PASS real mixed-DPI round trip, viewport bounds, retained selection, link target and live "
                 "theme");
    }
    void shortcuts() {
        ShowWindow(frame, SW_SHOWNORMAL);
        open(L"o07.pdf", 20);
        VERIFY(key('G', true) && GetFocus() == a.item(UI_PAGE));
        SetWindowTextW(GetFocus(), L"12");
        VERIFY(key('A', true));
        DWORD first{}, last{};
        SendMessageW(GetFocus(), EM_GETSEL, WPARAM(&first), LPARAM(&last));
        VERIFY(first == 0 && last == 2 && !key('C', true) && !key(VK_HOME, true));
        VERIFY(key(VK_RETURN));
        settled();
        VERIFY(a.layout.page == 11);
        VERIFY(key(VK_END, true));
        settled();
        VERIFY(a.layout.page == 19);
        VERIFY(key(VK_LEFT, false, false, true));
        settled();
        VERIFY(a.layout.page == 11);
        VERIFY(key(VK_RIGHT, false, false, true));
        settled();
        VERIFY(a.layout.page == 19);
        VERIFY(key(VK_HOME, true));
        settled();
        VERIFY(a.layout.page == 0);
        cmd(C_SINGLE);
        VERIFY(key(VK_NEXT));
        settled();
        VERIFY(a.layout.page == 1);
        VERIFY(key(VK_PRIOR));
        settled();
        VERIFY(a.layout.page == 0);
        cmd(C_CONTINUOUS);
        VERIFY(key('1', true));
        settled();
        VERIFY(a.layout.opts.zoom == 1 && a.layout.opts.fit == Fit::Manual);
        VERIFY(key(VK_ADD, true));
        settled();
        VERIFY(a.layout.opts.zoom > 1);
        VERIFY(key(VK_SUBTRACT, true));
        settled();
        VERIFY(a.layout.opts.zoom == 1);
        VERIFY(key('2', true));
        settled();
        VERIFY(a.layout.opts.fit == Fit::Width);
        VERIFY(key('0', true));
        settled();
        VERIFY(a.layout.opts.fit == Fit::Page);
        VERIFY(key('R', true));
        settled();
        VERIFY(a.layout.opts.rotation == 1);
        VERIFY(key('R', true, true));
        settled();
        VERIFY(a.layout.opts.rotation == 0);
        VERIFY(key(VK_F4));
        settled();
        VERIFY(a.panel == Panel::Pages);
        VERIFY(key(VK_F4));
        settled();
        VERIFY(a.panel == Panel::Hidden);
        VERIFY(key(VK_F11));
        VERIFY(a.full);
        VERIFY(key('F', true) && GetFocus() == a.item(UI_FIND));
        SetWindowTextW(GetFocus(), L"Observation 0003");
        VERIFY(key(VK_F3));
        settled();
        VERIFY(a.find.match && a.layout.page == 2);
        VERIFY(key(VK_F3, false, true));
        settled();
        VERIFY(a.find.match && a.find.wrapped);
        VERIFY(key(VK_ESCAPE) && !a.findBar && a.full);
        VERIFY(key(VK_ESCAPE));
        settled();
        VERIFY(!a.full && a.loaded());
        VERIFY(key('A', true));
        settled();
        VERIFY(a.selection.valid());
        VERIFY(key(VK_ESCAPE) && !a.selection.valid() && a.loaded());
        auto generation = a.gen.document;
        VERIFY(key(VK_F5));
        settled();
        VERIFY(a.gen.document != generation && a.layout.page == 2);
        auto focus = GetFocus();
        VERIFY(key(VK_TAB) && GetFocus() != focus);
        VERIFY(key(VK_TAB, false, true) && GetFocus() == focus);
        VERIFY(key('W', true));
        settled();
        VERIFY(!a.loaded());
        ShowWindow(frame, SW_HIDE);
        puts("PASS keyboard navigation, editing focus, Tab order, zoom, rotation, search, Escape priority, "
             "reload and close");
    }
    void pointerChecks() {
        ShowWindow(frame, SW_SHOWNORMAL);
        open(L"m04-links.pdf", 4);
        cmd(C_SINGLE);
        SetWindowTextW(a.item(UI_ZOOM), L"200%");
        a.commitField(UI_ZOOM);
        settled();
        cmd(C_HAND);
        a.scroll(a.layout.maxX() / 2, a.layout.maxY() / 2);
        settled();
        auto startX = a.layout.x, startY = a.layout.y;
        SendMessageW(a.canvas, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(420, 340));
        SendMessageW(a.canvas, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(378, 282));
        SendMessageW(a.canvas, WM_LBUTTONUP, 0, MAKELPARAM(378, 282));
        settled();
        VERIFY(a.layout.x == startX + 42 && a.layout.y == startY + 58);
        POINT wheel{277, 246};
        auto anchor = a.layout.anchor({277, 246});
        ClientToScreen(a.canvas, &wheel);
        SendMessageW(a.canvas, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, WHEEL_DELTA),
                     MAKELPARAM(wheel.x, wheel.y));
        settled();
        auto pinned = a.layout.anchor({277, 246});
        VERIFY(a.layout.opts.zoom > 2 && anchor.page == pinned.page);
        VERIFY(std::abs(anchor.uv.x - pinned.uv.x) < .001 && std::abs(anchor.uv.y - pinned.uv.y) < .001);
        cmd(C_SELECT_TOOL);
        cmd(C_FIT);
        for (int dpi : {96, 144, 192, 288}) {
            RECT bounds{0, 0, MulDiv(930, dpi, 96), MulDiv(685, dpi, 96)};
            SendMessageW(frame, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), LPARAM(&bounds));
            settled();
            auto rotation = a.layout.opts.rotation;
            auto f = a.layout.frame(0);
            auto link = f.device({100. / 612, 1. - 150. / 792}, rotation);
            a.mouseMove(link);
            settled();
            VERIFY(a.linkAt(0, link) && a.linkAt(0, link)->target.page == 3);
            cmd(C_SELECT);
            settled();
            VERIFY(a.selection.valid());
            auto& text = *a.selection.data;
            auto begin = text.value.find(L"Look for small");
            VERIFY(begin != std::wstring::npos);
            auto letter = [&](int n) {
                auto b = text.boxes.at(begin + n);
                return f.device({(b.left + b.right) / 2., (b.top + b.bottom) / 2.}, rotation);
            };
            auto p = letter(0), q = letter(13);
            a.mouseDown(p, false);
            a.mouseMove(q);
            a.mouseUp(q);
            settled();
            VERIFY(a.selection.valid());
            VERIFY(a.selection.data->value.substr(a.selection.first, a.selection.after - a.selection.first) ==
                   L"Look for small");
            cmd(C_CW);
            settled();
        }
        cmd(C_CLOSE);
        settled();
        ShowWindow(frame, SW_HIDE);
        puts("PASS native hand drag, Ctrl+wheel at off-center pointer, text and link hit testing across "
             "96-288 DPI and four rotations");
    }
    void feedback() {
        ShowWindow(frame, SW_SHOWNORMAL);
        auto out = _wfopen(L".build/feedback.csv", L"wb");
        VERIFY(out);
        struct Guard {
            FILE* f;
            ~Guard() { fclose(f); }
        } guard{out};
        fprintf(out, "sample,run,milliseconds\n");
        auto probe = [&](const char* scenario, int index) {
            tabPosted = steady_clock::now();
            VERIFY(PostMessageW(frame, WM_KEYDOWN, VK_TAB, 0));
            waitUntil([] { return !tabPosted; });
            fprintf(out, "%s,%d,%.5f\n", scenario, index, tabTime);
        };
        for (int i = 1; i <= 30; ++i) {
            drop(fixture(L"o07.pdf"));
            VERIFY(a.phase == Phase::Opening && a.engine.active());
            probe("open", i);
            settled();
            VERIFY(a.ready() && a.doc.pages == 20);
            a.navigate(12);
            a.pump();
            VERIFY(a.engine.active());
            probe("render", i);
            settled();
            cmd(C_FIND);
            SetWindowTextW(a.item(UI_FIND), L"Absent from the twenty page test");
            cmd(C_NEXT_MATCH);
            VERIFY(a.find.active);
            probe("search", i);
            settled();
            VERIFY(a.find.hint == L"No matches");
            cmd(C_HIDE_FIND);
        }
        auto printer = CreateDCW(L"WINSPOOL", L"Microsoft Print to PDF", nullptr, nullptr);
        VERIFY(printer);
        PrintPlan plan{
            L"Print response test", fullPath(L".build\\feedback-print.pdf"), {{1, 4}}, a.doc.pages};
        a.io.print(printer, plan);
        a.placeControls();
        a.syncControls();
        for (int i = 1; i <= 30; ++i) {
            VERIFY(a.io.active());
            probe("print", i);
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 3, QS_ALLINPUT);
        }
        settled(60000);
        VERIFY(a.message == L"Print job submitted.");
        puts("PASS 30 posted Tab-to-focus-paint samples each during open, render, search and print");
        cmd(C_CLOSE);
        settled();
        open(L"s02-scan.pdf", 31);
        cmd(C_PAGES);
        settled();
        for (int i = 0; i < 8; ++i) {
            cmd(C_NEXT);
            settled();
        }
        open(L"s01-long.pdf", 2000);
        PROCESS_MEMORY_COUNTERS_EX mem{};
        VERIFY(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem),
                                    sizeof(mem)));
        printf("Stress replacement including both sessions and earlier scenarios: peak private %zu bytes, "
               "peak working %zu bytes\n",
               mem.PeakPagefileUsage, mem.PeakWorkingSetSize);
        VERIFY(mem.PeakPagefileUsage <= 384 * MiB);
        cmd(C_CLOSE);
        settled();
    }
    void checkScreens() {
        a.initial(L"");
        screenshot(frame, L"empty");
        open(L"o07.pdf", 20);
        screenshot(frame, L"reader");
        VERIFY(a.layout.page == 0 && a.layout.opts.continuous);
        cmd(C_NEXT);
        settled();
        VERIFY(a.layout.page == 1);
        cmd(C_LAST);
        settled();
        VERIFY(a.layout.page == 19);
        cmd(C_BACK);
        settled();
        VERIFY(a.layout.page == 1);
        cmd(C_FORWARD);
        settled();
        VERIFY(a.layout.page == 19);
        cmd(C_FIRST);
        settled();
        SetWindowTextW(a.item(UI_PAGE), L"21");
        a.commitField(UI_PAGE);
        VERIFY(a.layout.page == 0);
        SetWindowTextW(a.item(UI_PAGE), L"7");
        a.commitField(UI_PAGE);
        settled();
        VERIFY(a.layout.page == 6);
        cmd(C_SINGLE);
        cmd(C_NEXT);
        settled();
        VERIFY(a.layout.page == 7 && !a.layout.opts.continuous);
        cmd(C_CONTINUOUS);
        cmd(C_WIDTH);
        settled();
        VERIFY(a.layout.opts.fit == Fit::Width && a.layout.page == 7);
        cmd(C_PAGES);
        settled();
        VERIFY(a.thumbs.size() > 0);
        cmd(C_FIND);
        SetWindowTextW(a.item(UI_FIND), L"Observation 0011");
        cmd(C_NEXT_MATCH);
        settled();
        VERIFY(a.find.match && a.find.match->page == 10 && a.layout.page == 10);
        screenshot(frame, L"find");
        cmd(C_NEXT_MATCH);
        settled();
        VERIFY(a.find.wrapped && a.find.match && a.find.match->page == 10);
        cmd(C_PREV_MATCH);
        settled();
        VERIFY(a.find.wrapped && a.find.match && a.find.match->page == 10);
        SetWindowTextW(a.item(UI_FIND), L"Not in this document");
        cmd(C_NEXT_MATCH);
        settled();
        VERIFY(!a.find.match && a.find.hint == L"No matches");
        cmd(C_HIDE_FIND);
        cmd(C_SIDEBAR);
        cmd(C_FIT);
        settled();
        cmd(C_CW);
        settled();
        VERIFY(a.layout.opts.rotation == 1);
        cmd(C_CCW);
        settled();
        VERIFY(a.layout.opts.rotation == 0);
        cmd(C_FULLSCREEN);
        VERIFY(a.full);
        a.original.showCmd = SW_HIDE;
        a.escape();
        settled();
        VERIFY(!a.full);
        SetWindowTextW(a.item(UI_ZOOM), L"800%");
        a.commitField(UI_ZOOM);
        settled();
        VERIFY(a.layout.frame(a.layout.page).zoom == 8 && a.layout.maxX() > 0);
        auto at = a.center();
        auto before = a.layout.anchor(at);
        a.zoom(-1, at);
        settled();
        auto after = a.layout.anchor(at);
        VERIFY(before.page == after.page && std::abs(after.uv.x - before.uv.x) < .001 &&
               std::abs(after.uv.y - before.uv.y) < .001);
        cmd(C_FIT);
        settled();
        puts("PASS toolbar, navigation, history, layout, fit, fullscreen, search, zoom");
    }
    void textAndLinks() {
        open(L"m01-arabic.pdf", 1);
        cmd(C_SELECT);
        settled();
        VERIFY(a.selection.valid() && a.selection.data->value.find(L"مرحبا") != std::wstring::npos);
        screenshot(frame, L"arabic-selection");
        inDialog = [](HWND h) {
            VERIFY(GetDlgItem(h, UI_VALUE));
            VERIFY(controlText(GetDlgItem(h, UI_VALUE)).find(L"مرحبا") != std::wstring::npos);
            screenshot(h, L"page-text");
            SendMessageW(h, WM_COMMAND, IDOK, 0);
        };
        int prev = dialogs;
        cmd(C_TEXT);
        settled();
        VERIFY(dialogs > prev);
        inDialog = {};
        open(L"m02-mixed-scan.pdf", 2);
        cmd(C_SELECT);
        settled();
        VERIFY(!a.selection.valid() && a.message.find(L"no extractable") != std::wstring::npos);
        cmd(C_FIND);
        SetWindowTextW(a.item(UI_FIND), L"Observation 0002");
        cmd(C_PREV_MATCH);
        settled();
        VERIFY(a.find.match && a.layout.page == 1 && a.find.wrapped);
        cmd(C_HIDE_FIND);
        open(L"m04-links.pdf", 4);
        cmd(C_OUTLINE);
        settled();
        VERIFY(a.tree.size() == 2);
        TreeView_Expand(a.item(UI_TREE), a.tree[1].row, TVE_EXPAND);
        settled();
        VERIFY(a.tree.size() == 4);
        screenshot(frame, L"bookmarks");
        for (int i = 0; i < 4; ++i) {
            auto frame0 = a.layout.frame(0);
            auto p = frame0.device({100. / 612, 1. - 150. / 792}, i);
            a.mouseMove(p);
            settled();
            auto link = a.linkAt(0, p);
            VERIFY(link && link->target.page == 3);
            auto web = frame0.device({244. / 612, 1. - 150. / 792}, i);
            auto blocked = frame0.device({376. / 612, 1. - 150. / 792}, i);
            VERIFY(a.linkAt(0, web) && a.linkAt(0, web)->target.url == L"https://example.org/guide?q=leaf");
            VERIFY(a.linkAt(0, blocked) && !a.linkAt(0, blocked)->target.enabled());
            cmd(C_CW);
            settled();
        }
        auto at = a.layout.frame(0).device({100. / 612, 1. - 150. / 792}, 0);
        a.mouseDown(at, false);
        a.mouseUp(at);
        settled();
        VERIFY(a.layout.page == 3);
        cmd(C_BACK);
        settled();
        VERIFY(a.layout.page == 0);
        cmd(C_SIDEBAR);
        open(L"m03-sizes.pdf", 5);
        cmd(C_NEXT);
        settled();
        VERIFY(a.layout.geometry(1).points.w == 595);
        cmd(C_NEXT);
        settled();
        VERIFY(a.layout.geometry(2).points.w == 480);
        for (int i = 0; i < 4; ++i) {
            cmd(C_SELECT);
            settled();
            VERIFY(a.selection.valid());
            auto& t = *a.selection.data;
            size_t offset = t.value.find(L"Look for small differences");
            VERIFY(offset != t.value.npos);
            auto middle = [&](int index) {
                auto b = t.boxes[offset + index];
                return a.layout.frame(2).device({(b.left + b.right) * .5, (b.top + b.bottom) * .5}, i);
            };
            auto p = middle(0), q = middle(13);
            a.mouseDown(p, false);
            a.mouseMove(q);
            a.mouseUp(q);
            settled();
            VERIFY(a.selection.valid());
            VERIFY(a.selection.data->value.substr(a.selection.first, a.selection.after - a.selection.first) ==
                   L"Look for small");
            cmd(C_CW);
            settled();
        }
        puts("PASS Arabic, current page dialog, scanned text fallback, search, bookmarks, links, crop, "
             "selection and all view rotations");
    }
    void switching() {
        open(L"o02 دليل المدينة.pdf", 2);
        auto saved = a.gen.document;
        int n = dialogs;
        inDialog = [](HWND h) {
            VERIFY(!controlText(GetDlgItem(h, UI_LABEL)).empty());
            screenshot(h, L"alert");
            PostMessageW(h, WM_CLOSE, 0, 0);
        };
        drop(fixture(L"invalid.pdf"));
        settled();
        VERIFY(dialogs > n && a.gen.document == saved && a.ready());
        inDialog = [](HWND h) { SendMessageW(h, WM_COMMAND, IDCANCEL, 0); };
        drop(fixture(L"m07-protected.pdf"));
        settled();
        VERIFY(a.gen.document == saved && a.ready());
        bool tried = false;
        inDialog = [&](HWND h) {
            VERIFY(GetDlgItem(h, UI_VALUE));
            if (!tried)
                screenshot(h, L"password");
            SetDlgItemTextW(h, UI_VALUE, tried ? L"leaf" : L"incorrect");
            if (tried)
                VERIFY(controlText(GetDlgItem(h, UI_LABEL)).find(L"incorrect") != std::wstring::npos);
            tried = true;
            SendMessageW(h, WM_COMMAND, IDOK, 0);
        };
        open(L"m07-protected.pdf", 3);
        inDialog = {};
        VERIFY(tried && !a.doc.canCopy && !a.doc.canPrint);
        SendMessageW(frame, WM_INITMENU, WPARAM(a.menu), 0);
        VERIFY(!IsWindowEnabled(a.item(C_PRINT)) && !IsWindowEnabled(a.item(C_EDIT)));
        cmd(C_EDIT);
        VERIFY(!a.editor.active && !a.editor.dirty());
        for (int id :
             {C_PRINT, C_COPY, C_COPY_PAGE, C_TEXT, C_SELECT, C_EDIT, C_ADD_TEXT, C_ROTATE_PAGE, C_SAVE_EDIT})
            VERIFY((GetMenuState(a.menu, id, MF_BYCOMMAND) & MF_GRAYED) != 0);
        open(L"s01-long.pdf", 2000);
        SendMessageW(frame, WM_INITMENU, WPARAM(a.menu), 0);
        VERIFY(IsWindowEnabled(a.item(C_PRINT)));
        for (int id : {C_PRINT, C_COPY_PAGE, C_TEXT, C_SELECT})
            VERIFY((GetMenuState(a.menu, id, MF_BYCOMMAND) & MF_GRAYED) == 0);
        cmd(C_PAGES);
        settled();
        cmd(C_LAST);
        settled();
        VERIFY(a.layout.page == 1999 && a.thumbs.entries().size() < 24);
        cmd(C_FIRST);
        settled();
        cmd(C_FIND);
        SetWindowTextW(a.item(UI_FIND), L"End of trail");
        cmd(C_NEXT_MATCH);
        SetWindowTextW(a.item(UI_FIND), L"Observation 0003");
        cmd(C_NEXT_MATCH);
        settled();
        VERIFY(a.find.match && a.find.match->page == 2);
        for (int i = 0; i < 28; ++i) {
            a.navigate((i * 157) % 2000);
            cmd(i % 2 ? C_PLUS : C_MINUS);
            if (!(i % 3))
                dispatch();
        }
        drop(fixture(L"s05-vector.pdf"));
        drop(fixture(L"o03.pdf"));
        cmd(C_RELOAD);
        settled();
        VERIFY(a.ready() && a.doc.pages == 3 && !a.find.match);
        cmd(C_LAST);
        settled();
        cmd(C_RELOAD);
        settled();
        VERIFY(a.layout.page == 2);
        cmd(C_CLOSE);
        settled();
        VERIFY(a.phase == Phase::Empty && !a.doc.source);
        puts("PASS Unicode drops, failed replacement, password retry/cancel, permissions, 2000 pages, rapid "
             "switching, reload and close");
    }
    void tools() {
        open(L"m01-arabic.pdf", 1);
        VERIFY(accessible(a.item(UI_PAGE)).find(L"Go to page") != std::wstring::npos);
        VERIFY(accessible(a.item(UI_ZOOM)).find(L"Zoom") != std::wstring::npos);
        VERIFY(accessible(a.item(C_OPEN)) == L"Open");
        VERIFY(accessible(a.item(C_FIT)).find(L"Fit page") != std::wstring::npos);
        VERIFY(accessible(a.canvas).find(L"Page 1") != std::wstring::npos);
        inDialog = [](HWND h) {
            VERIFY(controlText(GetDlgItem(h, UI_TITLE)) == L"Field guide to city trees");
            VERIFY(controlText(GetDlgItem(h, UI_AUTHOR)) == L"Viewer Test Lab");
            screenshot(h, L"properties");
            SendMessageW(h, WM_COMMAND, IDOK, 0);
        };
        cmd(C_INFO);
        settled();
        inDialog = {};
        if (privateClipboard) {
            cmd(C_COPY_PAGE);
            settled();
            VERIFY(isolatedText().find(L"مرحبا") != std::wstring::npos);
            auto full = isolatedText();
            cmd(C_SELECT);
            settled();
            cmd(C_COPY);
            VERIFY(isolatedText() == full);
            cmd(C_PATH);
            VERIFY(isolatedText() == fixture(L"m01-arabic.pdf"));
            cmd(C_FIND);
            SetWindowTextW(a.item(UI_FIND), L"cItY GuIdE");
            cmd(C_NEXT_MATCH);
            settled();
            cmd(C_COPY);
            VERIFY(isolatedText() == L"City guide");
            cmd(C_HIDE_FIND);
            puts("PASS Unicode clipboard on a test-only window station, case-insensitive match keeps "
                 "original case");
        }
        inDialog = [](HWND h) {
            VERIFY(!IsDlgButtonChecked(h, UI_RECENT) && !IsDlgButtonChecked(h, UI_RESTORE));
            CheckDlgButton(h, UI_RECENT, BST_CHECKED);
            CheckDlgButton(h, UI_RESTORE, BST_CHECKED);
            screenshot(h, L"preferences");
            SendMessageW(h, WM_COMMAND, IDOK, 0);
        };
        cmd(C_PREFS);
        inDialog = {};
        VERIFY(a.settings.recent && a.settings.restore);
        open(L"o04.pdf", 5);
        cmd(C_LAST);
        settled();
        cmd(C_CLOSE);
        settled();
        open(L"o04.pdf", 5);
        VERIFY(a.layout.page == 4);
        cmd(C_CLEAR);
        cmd(C_CLOSE);
        settled();
        VERIFY(a.prefs.load().entries.empty());
        open(L"o04.pdf", 5);
        VERIFY(a.layout.page == 0);
        inDialog = [](HWND h) {
            CheckDlgButton(h, UI_RECENT, BST_UNCHECKED);
            CheckDlgButton(h, UI_RESTORE, BST_UNCHECKED);
            SendMessageW(h, WM_COMMAND, IDOK, 0);
        };
        cmd(C_PREFS);
        inDialog = {};
        VERIFY(a.prefs.load().entries.empty());
        for (int id : {C_KEYS, C_ABOUT}) {
            inDialog = [&](HWND h) {
                screenshot(h, id == C_KEYS ? L"keys" : L"about");
                SendMessageW(h, WM_COMMAND, IDOK, 0);
            };
            cmd(id);
            inDialog = {};
        }
        puts("PASS accessible names, properties, opt-in history, restore page, clearing and help dialogs");
        auto scratch = fs::absolute(".build") / (L"switch-" + std::to_wstring(GetTickCount64()));
        fs::create_directories(scratch);
        auto src = scratch / L"sample.pdf", backup = scratch / L"old.pdf", copy = scratch / L"stable.pdf";
        fs::copy_file(fixture(L"o07.pdf"), src);
        drop(src);
        settled();
        cmd(C_LAST);
        settled();
        auto gen = a.gen.document;
        fs::rename(src, backup);
        inDialog = [](HWND h) { PostMessageW(h, WM_CLOSE, 0, 0); };
        cmd(C_RELOAD);
        settled();
        inDialog = {};
        VERIFY(a.gen.document == gen && a.layout.page == 19 && a.doc.pages == 20);
        fs::copy_file(fixture(L"o03.pdf"), src);
        a.io.save(a.doc.source, copy, false);
        settled();
        VERIFY(fs::file_size(backup) == fs::file_size(copy));
        cmd(C_RELOAD);
        settled();
        VERIFY(a.gen.document != gen && a.layout.page == 2 && a.doc.pages == 3);
        drop(fixture(L"s05-vector.pdf"));
        a.cancelOpen();
        settled();
        VERIFY(a.doc.pages == 3 && a.ready());
        cmd(C_CLOSE);
        settled();
        fs::remove(src);
        fs::remove(backup);
        fs::remove(copy);
        fs::remove(scratch);
        puts("PASS missing reload retains document, stable UI copy, shorter replacement clamps page, "
             "canceled open");
    }
    void printing() {
        open(L"m05-form.pdf", 1);
        cmd(C_CW);
        settled();
        auto startPrint = [&](std::wstring filename) {
            auto printer = CreateDCW(L"WINSPOOL", L"Microsoft Print to PDF", nullptr, nullptr);
            VERIFY(printer);
            PrintPlan plan{L"Worker print", fullPath(filename), {{1, 1}}, a.doc.pages};
            a.io.print(printer, plan);
        };
        startPrint(L".build\\worker-print.pdf");
        cmd(C_PLUS);
        settled(45000);
        VERIFY(a.message == L"Print job submitted." && fs::file_size(L".build/worker-print.pdf") > 1000);
        Edit note{EditKind::Text, 0};
        note.label = {L"Draft", 24, RGB(220, 18, 20), Typeface::Bold};
        note.from = {.74, .31};
        a.revise(std::move(note));
        settled();
        VERIFY(a.editor.dirty());
        startPrint(L".build\\worker-edited-print.pdf");
        settled(45000);
        VERIFY(a.message == L"Print job submitted." &&
               fs::file_size(L".build/worker-edited-print.pdf") > 1000);
        cmd(C_UNDO);
        settled();
        VERIFY(!a.editor.dirty());
        puts("PASS print an unsaved edited draft to the Microsoft PDF driver");
        open(L"s01-long.pdf", 2000);
        startPrint(L".build\\worker-cancel.pdf");
        a.cancelTask();
        settled(30000);
        VERIFY(a.message.find(L"Canceled") != std::wstring::npos);
        cmd(C_CLOSE);
        settled();
        puts("PASS worker print with simultaneous zoom and rotated screen, spool cancellation and release");
    }
    void dialogsAndPicker() {
        open(L"o01.pdf", 1);
        auto prior = a.gen.document;
        inDialog = [](HWND h) { PostMessageW(h, WM_CLOSE, 0, 0); };
        cmd(C_OPEN);
        settled();
        VERIFY(a.gen.document == prior);
        inDialog = {};
        puts("PASS native file picker cancellation");
        int attempts = 0;
        bool accepted = false;
        inDialog = [&](HWND h) {
            ++attempts;
            auto ok = GetDlgItem(h, IDOK);
            if (attempts > 40) {
                PostMessageW(h, WM_CLOSE, 0, 0);
                return;
            }
            if (attempts < 6 || accepted || !ok || !IsWindowEnabled(ok))
                return;
            if (controlText(h) != L"Open PDF")
                return;
            accepted = true;
            PostMessageW(ok, BM_CLICK, 0, 0);
        };
        auto choice = pickFile(frame, false, fixture(L"o02 دليل المدينة.pdf"));
        if (!choice.empty())
            a.beginOpen(choice);
        settled();
        inDialog = {};
        VERIFY(a.doc.pages == 2 && a.gen.document != prior);
        puts("PASS native file picker selection with Arabic and spaces");
        inDialog = [](HWND h) { PostMessageW(h, WM_CLOSE, 0, 0); };
        cmd(C_SAVE);
        settled();
        VERIFY(!a.io.active());
        int visited = 0;
        bool seenScale = false;
        inDialog = [&](HWND h) {
            ++visited;
            if (visited > 35) {
                PostMessageW(h, WM_CLOSE, 0, 0);
                return;
            }
            if (visited == 6)
                SendMessageW(h, PSM_SETCURSEL, 1, 0);
            if (visited > 6) {
                HWND radio{};
                EnumChildWindows(
                    h,
                    [](HWND child, LPARAM p) -> BOOL {
                        if (GetDlgCtrlID(child) == UI_ACTUAL && controlText(child) == L"&Actual size") {
                            *reinterpret_cast<HWND*>(p) = child;
                            return FALSE;
                        }
                        return TRUE;
                    },
                    LPARAM(&radio));
                if (radio) {
                    seenScale = true;
                    SendMessageW(radio, BM_CLICK, 0, 0);
                    PostMessageW(h, WM_CLOSE, 0, 0);
                }
            }
        };
        PrintPlan plan;
        VERIFY(printDialog(frame, a.doc, a.layout.page, plan) == nullptr);
        VERIFY(visited > 0 && seenScale && plan.actual);
        settled();
        VERIFY(!a.io.active());
        inDialog = {};
        puts("PASS canceled native save and print dialogs");
        cmd(C_CLOSE);
        settled();
    }
    void highDpi() {
        open(L"m05-form.pdf", 1);
        cmd(C_FIT);
        cmd(C_PAGES);
        settled();
        for (int dpi : {96, 144, 192, 288}) {
            RECT bounds{0, 0, MulDiv(940, dpi, 96), MulDiv(680, dpi, 96)};
            SendMessageW(frame, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), LPARAM(&bounds));
            settled();
            VERIFY(a.layout.width > 500 && a.layout.height > 300 && a.layout.opts.dpi == dpi);
            screenshot(frame, L"scale-" + std::to_wstring(dpi));
        }
        a.setDpi(96);
        SetWindowPos(frame, nullptr, 0, 0, 535, 390, SWP_NOZORDER | SWP_NOACTIVATE);
        cmd(C_FIND);
        settled();
        screenshot(frame, L"compact");
        cmd(C_HIDE_FIND);
        SetWindowPos(frame, nullptr, 0, 0, 3840, 2160, SWP_NOZORDER | SWP_NOACTIVATE);
        cmd(C_SIDEBAR);
        cmd(C_WIDTH);
        settled();
        VERIFY(a.pages.size() <= pageBudget && a.layout.width >= 3700 && a.layout.height >= 2000);
        cmd(C_CLOSE);
        settled();
        SetWindowPos(frame, nullptr, 0, 0, 1100, 810, SWP_NOZORDER | SWP_NOACTIVATE);
        puts("PASS synthetic DPI layouts at 100, 150, 200 and 300 percent, 3840 x 2160 window");
    }
    void reuse(bool endurance = false) {
        int cycles = endurance ? 250 : 50;
        auto cycle = [&] {
            open(L"o07.pdf", 20);
            cmd(C_LAST);
            cmd(C_SELECT);
            settled();
            if (endurance) {
                VERIFY(a.layout.page == 19 && a.selection.valid());
                auto selected = a.selection.data.get();
                a.refreshTheme(a.colors.dark ? ThemeMode::Light : ThemeMode::Dark);
                RedrawWindow(frame, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
                VERIFY(a.selection.valid() && a.selection.data.get() == selected && a.layout.page == 19);
            }
            cmd(C_CLOSE);
            settled();
            VERIFY(!a.loaded() && !a.engine.active() && a.pages.size() == 0 && textBytes.current() == 0 &&
                   rasterFlight.current() == 0);
        };
        for (int i = 0; i < 5; ++i)
            cycle();
        auto mem = privateBytes();
        auto h = handles();
        auto gdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        printf("reuse base %lld bytes, %lu handles, %lu GDI\n", mem, h, gdi);
        for (int i = 1; i <= cycles; ++i) {
            cycle();
            if (i % 10 == 0)
                printf("reuse %d %lld bytes, %lu handles, %lu GDI\n", i, privateBytes(), handles(),
                       GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS));
        }
        VERIFY(privateBytes() <= mem + 10 * 1024 * 1024);
        VERIFY(handles() <= h + 3 && GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) <= gdi + 2);
        printf("PASS 5 warm-ups and %d open/read/close cycles%s\n", cycles,
               endurance ? " with theme changes and retained selections" : "");
    }
};
} // namespace pdf
int wmain(int argc, wchar_t** argv) {
    using namespace pdf;
    setvbuf(stdout, nullptr, _IONBF, 0);
    bool clipOnly = argc >= 2 && !wcscmp(argv[1], L"clipboard");
    bool picker = argc >= 2 && !wcscmp(argv[1], L"picker");
    bool timing = argc >= 2 && !wcscmp(argv[1], L"feedback");
    bool keys = argc >= 2 && !wcscmp(argv[1], L"keys");
    bool theme = argc >= 2 && !wcscmp(argv[1], L"theme");
    bool editor = argc >= 2 && !wcscmp(argv[1], L"editor");
    bool endurance = argc >= 2 && !wcscmp(argv[1], L"endurance");
    // A separate window station has its own clipboard. Never read or change
    // the user's clipboard in the test suite, even if creation is denied.
    if (clipOnly) {
        auto station = CreateWindowStationW(nullptr, 0, GENERIC_ALL, nullptr);
        USEROBJECTFLAGS flags{};
        DWORD size{};
        if (!station || !GetUserObjectInformationW(station, UOI_FLAGS, &flags, sizeof(flags), &size) ||
            (flags.dwFlags & WSF_VISIBLE) || !SetProcessWindowStation(station)) {
            fprintf(stderr, "Cannot isolate clipboard in a noninteractive window station. Error %lu\n",
                    GetLastError());
            return 3;
        }
    }
    auto desktopName = L"PDFViewerUI-" + std::to_wstring(GetCurrentProcessId());
    auto desktop = CreateDesktopW(desktopName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop || !SetThreadDesktop(desktop)) {
        fprintf(stderr, "Cannot create private test desktop. Error %lu\n", GetLastError());
        return 3;
    }
    if (clipOnly) {
        USEROBJECTFLAGS flags{};
        DWORD size{};
        if (!GetUserObjectInformationW(GetProcessWindowStation(), UOI_FLAGS, &flags, sizeof(flags), &size) ||
            (flags.dwFlags & WSF_VISIBLE))
            return 3;
        privateClipboard = true;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(OleInitialize(nullptr)))
        return 1;
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&controls);
    auto profile = fs::absolute(L".build/profile-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                                std::to_wstring(GetTickCount64()));
    if (!fs::create_directories(profile) || !SetEnvironmentVariableW(L"LOCALAPPDATA", profile.c_str())) {
        fputs("Could not create a new isolated UI profile.\n", stderr);
        return 3;
    }
    folder = fs::absolute(".build/fixtures");
    int result = 0;
    auto module = GetModuleHandleW(nullptr);
    WNDCLASSEXW c{sizeof(c)};
    c.lpfnWndProc = proc;
    c.hInstance = module;
    c.lpszClassName = frameClass;
    c.lpszMenuName = MAKEINTRESOURCEW(APP_MENU);
    RegisterClassExW(&c);
    frame = CreateWindowExW(WS_EX_ACCEPTFILES, frameClass, APP_NAME, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, 5,
                            5, 1100, 810, nullptr, nullptr, module, nullptr);
    auto timer = SetTimer(nullptr, 0, 60, dialogTimer);
    try {
        VERIFY(frame);
        UiTest checks{*app};
        if (clipOnly)
            checks.tools();
        else if (editor)
            checks.editing();
        else if (picker)
            checks.dialogsAndPicker();
        else if (timing)
            checks.feedback();
        else if (theme) {
            checks.themes();
            checks.windowsPreferences();
            checks.monitorMoves();
        } else if (keys) {
            checks.shortcuts();
            checks.pointerChecks();
        } else if (!endurance && (argc < 2 || wcscmp(argv[1], L"reuse"))) {
            checks.checkScreens();
            checks.textAndLinks();
            checks.switching();
            checks.highDpi();
            checks.tools();
            if (argc > 1)
                checks.printing();
        }
        if (argc > 1 && !clipOnly && !picker && !timing && !keys && !theme && !editor)
            checks.reuse(endurance);
        printf("Peak raster in flight: %zu bytes. Peak text reservation: %zu bytes.\n",
               rasterFlight.highWater(), textBytes.highWater());
        SendMessageW(frame, WM_CLOSE, 0, 0);
        waitUntil([] { return !IsWindow(frame); });
    } catch (const std::exception& e) {
        fprintf(stderr, "FAIL %s\n", e.what());
        result = 1;
    } catch (const Problem& e) {
        fwprintf(stderr, L"FAIL %ls\n", e.message.c_str());
        result = 1;
    }
    KillTimer(nullptr, timer);
    if (IsWindow(frame))
        DestroyWindow(frame);
    app.reset();
    OleUninitialize();
    return result;
}
