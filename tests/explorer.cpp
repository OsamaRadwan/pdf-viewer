// Opt-in live shell check on the interactive desktop. Scope all file and
// selection checks to one freshly created fixture folder.
#include "ids.h"
#include <windows.h>
#include <exdisp.h>
#include <shldisp.h>
#include <wrl/client.h>
#include <cstdio>
#include <filesystem>
#include <set>
#include <stdexcept>

namespace {
using Microsoft::WRL::ComPtr;
using namespace std::filesystem;
void require(bool ok, const char* why) {
    if (!ok)
        throw std::runtime_error(why);
}
struct Com {
    Com() { require(SUCCEEDED(OleInitialize(nullptr)), "Explorer OLE"); }
    ~Com() { OleUninitialize(); }
};
bool matches(FolderItem* item, const path& expected) {
    BSTR name{};
    if (FAILED(item->get_Path(&name)) || !name)
        return false;
    bool same = lstrcmpiW(name, expected.c_str()) == 0;
    SysFreeString(name);
    return same;
}
bool sameFolder(IShellFolderViewDual* view, const path& dir) {
    ComPtr<Folder> folder;
    ComPtr<Folder2> folder2;
    ComPtr<FolderItem> location;
    return SUCCEEDED(view->get_Folder(&folder)) && folder && SUCCEEDED(folder.As(&folder2)) &&
           SUCCEEDED(folder2->get_Self(&location)) && location && matches(location.Get(), dir);
}
bool selected(IShellFolderViewDual* view, const path& file) {
    ComPtr<FolderItems> items;
    ComPtr<FolderItem> item;
    long count{};
    VARIANT zero{};
    zero.vt = VT_I4;
    return SUCCEEDED(view->SelectedItems(&items)) && items && SUCCEEDED(items->get_Count(&count)) &&
           count == 1 && SUCCEEDED(items->Item(zero, &item)) && item && matches(item.Get(), file);
}
ComPtr<IWebBrowser2> shellWindow(IShellWindows* list, long i, HWND& h) {
    VARIANT index{};
    index.vt = VT_I4;
    index.lVal = i;
    ComPtr<IDispatch> dispatch;
    ComPtr<IWebBrowser2> browser;
    SHANDLE_PTR window{};
    if (FAILED(list->Item(index, &dispatch)) || !dispatch || FAILED(dispatch.As(&browser)) ||
        FAILED(browser->get_HWND(&window)) || !window)
        return {};
    h = HWND(window);
    return browser;
}
} // namespace

void verifyExplorer(HWND viewer, const std::wstring& pdf) {
    Com apartment;
    path file(pdf);
    auto dir = file.parent_path();
    ComPtr<IShellWindows> windows;
    require(SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER,
                                       IID_PPV_ARGS(windows.GetAddressOf()))),
            "Explorer is unavailable");
    // Do not close, select or navigate any existing Explorer window.
    std::set<HWND> initial;
    EnumWindows(
        [](HWND h, LPARAM data) -> BOOL {
            reinterpret_cast<std::set<HWND>*>(data)->insert(h);
            return TRUE;
        },
        LPARAM(&initial));
    require(PostMessageW(viewer, WM_COMMAND, C_FOLDER, 0), "Post Show in Folder");
    auto limit = GetTickCount64() + 15000;
    do {
        Sleep(100);
        long count{};
        if (FAILED(windows->get_Count(&count)))
            continue;
        for (long i = count - 1; i >= 0; --i) {
            HWND h{};
            auto browser = shellWindow(windows.Get(), i, h);
            if (!browser || initial.contains(h))
                continue;
            ComPtr<IDispatch> document;
            ComPtr<IShellFolderViewDual> view;
            if (FAILED(browser->get_Document(&document)) || !document || FAILED(document.As(&view)) ||
                !sameFolder(view.Get(), dir) || !selected(view.Get(), file))
                continue;
            puts(
                "PASS Show in Folder opened the generated folder and selected just the requested Arabic PDF");
            long tabs = 0;
            if (SUCCEEDED(windows->get_Count(&count))) {
                for (long j = 0; j < count; ++j) {
                    HWND other{};
                    if (shellWindow(windows.Get(), j, other) && other == h)
                        ++tabs;
                }
            }
            if (tabs == 1 && sameFolder(view.Get(), dir) && selected(view.Get(), file)) {
                require(SUCCEEDED(browser->Quit()), "Could not close test folder");
                auto stop = GetTickCount64() + 4000;
                while (IsWindow(h) && GetTickCount64() < stop)
                    Sleep(40);
                require(!IsWindow(h), "Test folder did not close");
                puts("PASS closed only the new test folder window");
            }
            return;
        }
    } while (GetTickCount64() < limit);
    throw std::runtime_error("No new Explorer window with expected selection");
}
