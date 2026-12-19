// Inspect only the release process launched by bench on its private desktop.
// This uses Windows UI Automation as an out-of-process client. It does not
// enable Narrator or synthesize input on the interactive desktop.
#include "ids.h"
#include <windows.h>
#include <initguid.h>
#include <uiautomation.h>
#include <wrl/client.h>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace {
using Microsoft::WRL::ComPtr;

void expect(bool ok, const char* reason) {
    if (!ok)
        throw std::runtime_error(reason);
}
struct Apartment {
    Apartment() { expect(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)), "COM apartment"); }
    ~Apartment() { CoUninitialize(); }
};
struct Modal {
    HWND dialog{};
    explicit Modal(HWND frame, int command) {
        expect(PostMessageW(frame, WM_COMMAND, command, 0), "Post dialog command");
        auto until = GetTickCount64() + 8000;
        while (!dialog && GetTickCount64() < until) {
            auto popup = GetLastActivePopup(frame);
            if (popup && popup != frame && GetWindow(popup, GW_OWNER) == frame && IsWindowVisible(popup))
                dialog = popup;
            else
                Sleep(10);
        }
        expect(dialog != nullptr, "Viewer modal window did not appear");
    }
    ~Modal() {
        PostMessageW(dialog, WM_COMMAND, IDCANCEL, 0);
        auto until = GetTickCount64() + 3000;
        while (IsWindow(dialog) && GetTickCount64() < until)
            Sleep(5);
    }
};
std::wstring nameOf(IUIAutomationElement* element) {
    BSTR text{};
    expect(SUCCEEDED(element->get_CurrentName(&text)), "UIA could not read an accessible name");
    std::wstring value(text ? text : L"", SysStringLen(text));
    SysFreeString(text);
    return value;
}

struct Client {
    ComPtr<IUIAutomation> api;
    Client() {
        expect(SUCCEEDED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
                                          IID_PPV_ARGS(api.GetAddressOf()))),
               "UI Automation client");
    }
    ComPtr<IUIAutomationElement> check(HWND parent, int id, std::wstring_view word, bool enabled = true) {
        auto handle = GetDlgItem(parent, id);
        expect(handle && IsWindowVisible(handle), "Control missing or hidden");
        ComPtr<IUIAutomationElement> element;
        expect(SUCCEEDED(api->ElementFromHandle(handle, element.GetAddressOf())), "ElementFromHandle");
        auto title = nameOf(element.Get());
        BOOL on{}, focusable{};
        expect(SUCCEEDED(element->get_CurrentIsEnabled(&on)), "UIA enabled state");
        expect(SUCCEEDED(element->get_CurrentIsKeyboardFocusable(&focusable)), "UIA focusable state");
        char name[512]{};
        WideCharToMultiByte(CP_UTF8, 0, title.c_str(), -1, name, sizeof(name), nullptr, nullptr);
        printf("Control %d: enabled %d, focusable %d, name %s\n", id, on, focusable, name);
        expect(title.find(word) != std::wstring::npos, "Wrong or missing UIA name");
        expect(bool(on) == enabled, "Wrong enabled state");
        expect(!enabled || focusable, "Control is not keyboard focusable");
        return element;
    }
    void descendant(HWND parent, int type, const wchar_t* title) {
        ComPtr<IUIAutomationElement> root;
        expect(SUCCEEDED(api->ElementFromHandle(parent, root.GetAddressOf())), "UIA root element");
        VARIANT kind{};
        kind.vt = VT_I4;
        kind.lVal = type;
        ComPtr<IUIAutomationCondition> condition;
        expect(SUCCEEDED(
                   api->CreatePropertyCondition(UIA_ControlTypePropertyId, kind, condition.GetAddressOf())),
               "UIA type condition");
        ComPtr<IUIAutomationElementArray> matches;
        expect(SUCCEEDED(root->FindAll(TreeScope_Descendants, condition.Get(), matches.GetAddressOf())),
               "UIA subtree");
        int count{};
        matches->get_Length(&count);
        for (int i = 0; i < count; ++i) {
            ComPtr<IUIAutomationElement> item;
            if (SUCCEEDED(matches->GetElement(i, item.GetAddressOf()))) {
                auto name = nameOf(item.Get());
                if (name == title) {
                    printf("Found accessible child: %ls\n", title);
                    return;
                }
            }
        }
        printf("Missing type %d child %ls among %d matches\n", type, title, count);
        throw std::runtime_error("Missing named UIA descendant");
    }
};
void action(HWND window, int command) {
    DWORD_PTR result{};
    expect(SendMessageTimeoutW(window, WM_COMMAND, command, 0, SMTO_ABORTIFHUNG, 5000, &result),
           "Viewer action");
}
} // namespace

void verifyAccessibility(HWND frame) {
    Apartment apartment;
    Client client;
    client.check(frame, C_OPEN, L"Open");
    client.check(frame, C_PREV, L"Previous", false);
    auto next = client.check(frame, C_NEXT, L"Next page");
    client.check(frame, UI_PAGE, L"Go to page");
    client.check(frame, UI_ZOOM, L"Zoom");
    client.check(frame, C_SIDEBAR, L"Show sidebar");
    client.check(frame, C_FIT, L"Fit page");
    client.check(frame, C_FIND, L"Find");
    client.check(frame, C_PRINT, L"Print");
    auto canvas = client.check(frame, UI_CANVAS, L"Page 1");
    CONTROLTYPEID type{};
    expect(SUCCEEDED(canvas->get_CurrentControlType(&type)) && type == UIA_PaneControlTypeId,
           "Document viewport should expose a pane");
    client.descendant(frame, UIA_MenuItemControlTypeId, L"File");
    client.descendant(frame, UIA_MenuItemControlTypeId, L"Help");
    ComPtr<IUIAutomationInvokePattern> invoke;
    expect(SUCCEEDED(next->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(invoke.GetAddressOf()))) &&
               invoke,
           "Next page invoke provider");
    expect(SUCCEEDED(invoke->Invoke()), "UIA Next page action");
    auto deadline = GetTickCount64() + 3000;
    while (!IsWindowEnabled(GetDlgItem(frame, C_PREV)) && GetTickCount64() < deadline)
        Sleep(8);
    client.check(frame, C_PREV, L"Previous page");
    client.check(frame, UI_CANVAS, L"Page 2");
    action(frame, C_PAGES);
    RedrawWindow(frame, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    client.check(frame, UI_LIST, L"Page thumbnails");
    client.descendant(GetDlgItem(frame, UI_LIST), UIA_ListItemControlTypeId, L"Page 2");
    action(frame, C_OUTLINE);
    deadline = GetTickCount64() + 3000;
    while (!IsWindowVisible(GetDlgItem(frame, UI_TREE)) && GetTickCount64() < deadline)
        Sleep(10);
    client.check(frame, C_SIDEBAR, L"Hide sidebar");
    client.check(frame, C_OUTLINE, L"selected");
    client.check(frame, UI_TREE, L"Document bookmarks");
    client.descendant(GetDlgItem(frame, UI_TREE), UIA_TreeItemControlTypeId, L"Section 1");
    action(frame, C_FIND);
    client.check(frame, UI_FIND, L"Find text");
    auto matchCase = client.check(frame, UI_CASE, L"Match case");
    ComPtr<IUIAutomationTogglePattern> toggle;
    expect(
        SUCCEEDED(matchCase->GetCurrentPatternAs(UIA_TogglePatternId, IID_PPV_ARGS(toggle.GetAddressOf()))) &&
            toggle,
        "UIA Match case toggle provider");
    ToggleState state{};
    expect(SUCCEEDED(toggle->get_CurrentToggleState(&state)) && state == ToggleState_Off,
           "Match case should start unchecked");
    // A provider may post the click and return from Toggle while the target
    // thread is still handling the previous window message. Wait for a state
    // change and compare it with the native button, without issuing a retry.
    int pending = 0;
    for (int i = 0; i < 10; ++i) {
        auto desired = (i % 2 == 0) ? ToggleState_On : ToggleState_Off;
        expect(SUCCEEDED(toggle->Toggle()), "Toggle Match case");
        deadline = GetTickCount64() + 2000;
        bool first = true;
        do {
            expect(SUCCEEDED(toggle->get_CurrentToggleState(&state)), "Read Match case state");
            if (state == desired)
                break;
            pending += first;
            first = false;
            Sleep(5);
        } while (GetTickCount64() < deadline);
        DWORD_PTR actual{};
        expect(SendMessageTimeoutW(GetDlgItem(frame, UI_CASE), BM_GETCHECK, 0, 0, SMTO_ABORTIFHUNG, 2000,
                                   &actual),
               "Read native Match case button");
        expect(state == desired && actual == (desired == ToggleState_On ? BST_CHECKED : BST_UNCHECKED),
               "Match case state disagrees with requested toggle");
    }
    printf(
        "PASS 10 individual Match case toggles, %d asynchronous transitions, UIA and native states agree\n",
        pending);
    client.check(frame, C_NEXT_MATCH, L"Next match");
    action(frame, C_HIDE_FIND);
    client.check(frame, C_EDIT, L"Edit PDF");
    action(frame, C_EDIT);
    client.check(frame, C_EDIT, L"Done editing");
    client.check(frame, C_PICK, L"Select, selected");
    client.check(frame, C_REWRITE, L"Edit text", false);
    client.check(frame, C_ADD_TEXT, L"Add text");
    client.check(frame, C_HIGHLIGHT, L"Highlight");
    client.check(frame, C_INK, L"Draw");
    client.check(frame, C_STYLE, L"Style");
    client.check(frame, C_REMOVE, L"Remove", false);
    client.check(frame, C_ROTATE_PAGE, L"Rotate page");
    client.check(frame, C_DELETE_PAGE, L"Delete page");
    client.check(frame, C_UNDO, L"Undo", false);
    client.check(frame, C_REDO, L"Redo", false);
    client.check(frame, C_SAVE_EDIT, L"Save as", false);
    action(frame, C_INK);
    client.check(frame, C_INK, L"Draw, selected");
    {
        Modal style(frame, C_STYLE);
        client.check(style.dialog, UI_POINTS, L"width");
        client.check(style.dialog, UI_COLOR, L"Color");
        client.check(style.dialog, IDOK, L"Apply");
    }
    action(frame, C_EDIT);
    client.check(frame, C_EDIT, L"Edit PDF");
    expect(!IsWindowVisible(GetDlgItem(frame, C_PICK)), "Editing tools should be hidden");
    puts("PASS editor toolbar names, enabled states, active tool and pen controls");
    {
        Modal info(frame, C_INFO);
        client.check(info.dialog, UI_FILENAME, L"File name");
        client.check(info.dialog, UI_PATH, L"Full path");
    }
    {
        Modal prefs(frame, C_PREFS);
        client.check(prefs.dialog, UI_RECENT, L"recent files");
        client.check(prefs.dialog, UI_RESTORE, L"last page");
        client.check(prefs.dialog, C_CLEAR, L"Clear History", false);
    }
    {
        Modal page(frame, C_TEXT);
        auto value = client.check(page.dialog, UI_VALUE, L"text");
        client.check(page.dialog, C_SELECT, L"Select All");
        client.check(page.dialog, C_COPY, L"Copy");
        ComPtr<IUIAutomationValuePattern> edit;
        expect(SUCCEEDED(value->GetCurrentPatternAs(UIA_ValuePatternId, IID_PPV_ARGS(edit.GetAddressOf()))) &&
                   edit,
               "UIA page-text value provider");
        BOOL readOnly{};
        expect(SUCCEEDED(edit->get_CurrentIsReadOnly(&readOnly)) && readOnly, "Page text is not read-only");
        BSTR text{};
        expect(SUCCEEDED(edit->get_CurrentValue(&text)), "UIA page text");
        bool found = text && wcsstr(text, L"Observation 0002");
        SysFreeString(text);
        expect(found, "UIA page text incomplete");
    }
    puts("PASS UI Automation names, focus, disabled and selected states, invoke, menus, outline and "
         "read-only page text");
}
