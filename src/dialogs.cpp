#include "ui.h"
#include <shlobj.h>
#include <commdlg.h>
#include <prsht.h>
#include <array>

namespace pdf {
std::wstring controlText(HWND handle) {
    std::wstring value(GetWindowTextLengthW(handle) + 1, 0);
    value.resize(GetWindowTextW(handle, value.data(), int(value.size())));
    return value;
}
void setText(HWND control, const std::wstring& s) {
    if (controlText(control) != s)
        SetWindowTextW(control, s.c_str());
}
bool toClipboard(HWND owner, std::wstring_view text) {
    if (text.empty())
        return false;
    auto size = (text.size() + 1) * sizeof(wchar_t);
    Reservation copy;
    if (!copy.acquire(textBytes, size))
        fail(L"This copy would exceed the 16 MiB text limit.");
    auto memory = GlobalAlloc(GMEM_MOVEABLE, size);
    auto data = memory ? static_cast<wchar_t*>(GlobalLock(memory)) : nullptr;
    if (data) {
        memcpy(data, text.data(), text.size() * sizeof(wchar_t));
        data[text.size()] = 0;
        GlobalUnlock(memory);
        if (OpenClipboard(owner)) {
            bool sent = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
            CloseClipboard();
            if (sent)
                return true;
        }
    }
    if (memory)
        GlobalFree(memory);
    fail(L"The Windows clipboard is unavailable. Try copying again.");
}
std::wstring pickFile(HWND owner, bool save, const std::wstring& suggested) {
    IFileDialog* dlg{};
    if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr,
                                CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))))
        fail(L"Windows could not open the file dialog.");
    struct Guard {
        IFileDialog* d;
        ~Guard() { d->Release(); }
    } guard{dlg};
    FILEOPENDIALOGOPTIONS opts{};
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_DONTADDTORECENT | FOS_NOCHANGEDIR |
                    (save ? FOS_OVERWRITEPROMPT : FOS_FILEMUSTEXIST));
    COMDLG_FILTERSPEC types[] = {{L"PDF documents", L"*.pdf"}, {L"All files", L"*.*"}};
    dlg->SetFileTypes(save ? 1 : 2, types);
    dlg->SetDefaultExtension(L"pdf");
    dlg->SetTitle(save ? L"Save a copy" : L"Open PDF");
    if (!suggested.empty())
        dlg->SetFileName(suggested.c_str());
    auto hr = dlg->Show(owner);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return {};
    IShellItem* file{};
    if (FAILED(hr) || FAILED(dlg->GetResult(&file)))
        fail(L"Unable to select a file.");
    PWSTR path{};
    hr = file->GetDisplayName(SIGDN_FILESYSPATH, &path);
    file->Release();
    if (FAILED(hr) || !path)
        fail(L"Choose a file on a Windows drive or a shared folder.");
    std::wstring choice(path);
    CoTaskMemFree(path);
    return choice;
}
void newWindow() {
    std::wstring exe(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, exe.data(), DWORD(exe.size()));
    if (!n || n >= exe.size())
        systemError(L"Cannot find the application path.");
    exe.resize(n);
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    auto cmd = L"\"" + exe + L"\"";
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup,
                        &process))
        systemError(L"Could not open a new window.");
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}
void openFolder(const std::wstring& path) {
    PIDLIST_ABSOLUTE id{};
    if (FAILED(SHParseDisplayName(path.c_str(), nullptr, &id, 0, nullptr)))
        fail(L"Windows could not find this file. It may have moved.");
    auto result = SHOpenFolderAndSelectItems(id, 0, nullptr, 0);
    CoTaskMemFree(id);
    if (FAILED(result))
        fail(L"Windows could not show this file in its folder.");
}

namespace {
struct PasswordDialog {
    Password* out;
    bool retry;
};
INT_PTR CALLBACK alertProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_INITDIALOG) {
        auto text = reinterpret_cast<const wchar_t*>(l);
        auto label = GetDlgItem(h, UI_LABEL);
        RECT bounds{};
        GetClientRect(label, &bounds);
        RECT needed = bounds;
        HDC dc = GetDC(label);
        auto old = SelectObject(dc, HFONT(SendMessageW(label, WM_GETFONT, 0, 0)));
        DrawTextW(dc, text, -1, &needed, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, old);
        ReleaseDC(label, dc);
        if (needed.bottom > bounds.bottom || needed.right > bounds.right || !SetWindowTextW(label, text)) {
            // Let Windows size longer system diagnostics. Never truncate them.
            EndDialog(h, -2);
            return TRUE;
        }
        return TRUE;
    }
    if (msg == WM_COMMAND && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) {
        EndDialog(h, LOWORD(w));
        return TRUE;
    }
    return FALSE;
}
struct PrefDialog {
    Preferences* file;
    Settings* settings;
};
template <class T> T* dataFor(HWND h) {
    return reinterpret_cast<T*>(GetWindowLongPtrW(h, DWLP_USER));
}
struct StyleDialog {
    TextSpec spec;
    bool pen{}, marker{};
};
INT_PTR CALLBACK styleProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(h, DWLP_USER, l);
        auto& data = *dataFor<StyleDialog>(h);
        auto& spec = data.spec;
        if (data.pen) {
            if (data.marker) {
                SetWindowTextW(h, L"Highlight color");
                SetDlgItemTextW(h, UI_LABEL, L"Highlight opacity is 47%.");
                ShowWindow(GetDlgItem(h, UI_POINTS), SW_HIDE);
            }
        } else {
            bool adding = spec.originalFont.empty();
            SetWindowTextW(h, adding ? L"Add text" : L"Edit text");
            if (adding)
                SetDlgItemTextW(h, IDOK, L"Add");
            auto field = GetDlgItem(h, UI_VALUE);
            SendMessageW(field, EM_SETLIMITTEXT, maxEditText, 0);
            SetWindowTextW(field, spec.text.c_str());
            SendMessageW(field, EM_SETSEL, 0, -1);
            auto list = GetDlgItem(h, UI_FONT);
            SendMessageW(list, CB_SETITEMHEIGHT, 0, MulDiv(22, GetDpiForWindow(h), 96));
            SendMessageW(list, CB_SETITEMHEIGHT, WPARAM(-1), MulDiv(20, GetDpiForWindow(h), 96));
            if (!adding)
                SendMessageW(list, CB_ADDSTRING, 0, LPARAM((L"Original · " + spec.originalFont).c_str()));
            for (auto face : {L"Sans serif", L"Sans serif bold", L"Serif", L"Monospace"})
                SendMessageW(list, CB_ADDSTRING, 0, LPARAM(face));
            SendMessageW(list, CB_SETCURSEL, int(spec.face) - int(adding), 0);
        }
        wchar_t value[32]{};
        swprintf(value, 32, L"%.7g", spec.points);
        SendDlgItemMessageW(h, UI_POINTS, EM_SETLIMITTEXT, 10, 0);
        SetDlgItemTextW(h, UI_POINTS, value);
        return TRUE;
    }
    auto data = dataFor<StyleDialog>(h);
    if (!data)
        return FALSE;
    auto& spec = data->spec;
    if (msg == WM_DRAWITEM && w == UI_SWATCH) {
        auto& d = *reinterpret_cast<DRAWITEMSTRUCT*>(l);
        fill(d.hDC, d.rcItem, spec.color);
        outline(d.hDC, d.rcItem, GetSysColor(COLOR_GRAYTEXT));
        return TRUE;
    }
    if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(w) == IDCANCEL)) {
        EndDialog(h, IDCANCEL);
        return TRUE;
    }
    if (msg != WM_COMMAND)
        return FALSE;
    if (LOWORD(w) == UI_COLOR) {
        COLORREF choices[16]{RGB(0, 0, 0),      RGB(255, 255, 255), RGB(38, 56, 76),   RGB(0, 96, 200),
                             RGB(0, 130, 110),  RGB(196, 45, 45),   RGB(136, 63, 190), RGB(251, 127, 27),
                             RGB(255, 224, 40), RGB(255, 152, 202), RGB(78, 220, 162), RGB(58, 178, 240)};
        CHOOSECOLORW color{sizeof(color)};
        color.hwndOwner = h;
        color.rgbResult = spec.color;
        color.lpCustColors = choices;
        color.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (ChooseColorW(&color)) {
            spec.color = color.rgbResult;
            InvalidateRect(GetDlgItem(h, UI_SWATCH), nullptr, TRUE);
        }
        return TRUE;
    }
    if (LOWORD(w) == IDOK) {
        if (!data->marker) {
            auto s = controlText(GetDlgItem(h, UI_POINTS));
            std::replace(s.begin(), s.end(), L',', L'.');
            wchar_t* end{};
            float points = wcstof(s.c_str(), &end);
            if (!end || *end || !std::isfinite(points) || points < (data->pen ? .25f : 1.f) ||
                points > (data->pen ? 48.f : 1000.f)) {
                alert(h, data->pen ? L"Enter a pen width from 0.25 to 48 points."
                                   : L"Enter a size from 1 to 1000 points.");
                SetFocus(GetDlgItem(h, UI_POINTS));
                return TRUE;
            }
            spec.points = points;
        }
        if (!data->pen) {
            spec.text = controlText(GetDlgItem(h, UI_VALUE));
            if (spec.text.find_first_not_of(L" \t\r\n") == spec.text.npos) {
                alert(h, L"Enter some text. To remove the selected object, choose Remove in the editor.");
                SetFocus(GetDlgItem(h, UI_VALUE));
                return TRUE;
            }
            auto index = SendDlgItemMessageW(h, UI_FONT, CB_GETCURSEL, 0, 0);
            if (index == CB_ERR)
                return TRUE;
            spec.face = Typeface(int(index) + int(spec.originalFont.empty()));
        }
        EndDialog(h, IDOK);
        return TRUE;
    }
    return FALSE;
}
INT_PTR CALLBACK decisionProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_INITDIALOG) {
        if (l) {
            SetDlgItemTextW(h, UI_LABEL, reinterpret_cast<const wchar_t*>(l));
            SetFocus(GetDlgItem(h, IDCANCEL));
            return FALSE;
        }
        return TRUE;
    }
    if (msg == WM_CLOSE ||
        (msg == WM_COMMAND && (LOWORD(w) == IDYES || LOWORD(w) == IDNO || LOWORD(w) == IDCANCEL))) {
        EndDialog(h, msg == WM_CLOSE ? IDCANCEL : LOWORD(w));
        return TRUE;
    }
    return FALSE;
}
INT_PTR CALLBACK passwordProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(h, DWLP_USER, l);
        if (dataFor<PasswordDialog>(h)->retry)
            SetDlgItemTextW(h, UI_LABEL, L"That password was incorrect. Try again.");
        SendDlgItemMessageW(h, UI_VALUE, EM_SETLIMITTEXT, 256, 0);
        return TRUE;
    }
    if ((msg == WM_COMMAND && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) || msg == WM_CLOSE) {
        bool ok = msg == WM_COMMAND && LOWORD(w) == IDOK;
        auto& pass = *dataFor<PasswordDialog>(h)->out;
        if (ok)
            GetDlgItemTextW(h, UI_VALUE, pass.wide.data(), int(pass.wide.size()));
        SetDlgItemTextW(h, UI_VALUE, L"");
        SendDlgItemMessageW(h, UI_VALUE, EM_EMPTYUNDOBUFFER, 0, 0);
        EndDialog(h, ok ? IDOK : IDCANCEL);
        return TRUE;
    }
    return FALSE;
}
INT_PTR CALLBACK prefsProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(h, DWLP_USER, l);
        auto& s = *dataFor<PrefDialog>(h)->settings;
        CheckDlgButton(h, UI_RECENT, s.recent ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(h, UI_RESTORE, s.restore ? BST_CHECKED : BST_UNCHECKED);
        EnableWindow(GetDlgItem(h, C_CLEAR), !s.entries.empty());
        return TRUE;
    }
    if (msg != WM_COMMAND)
        return FALSE;
    int command = LOWORD(w);
    if (command == IDCANCEL) {
        EndDialog(h, command);
        return TRUE;
    }
    if (command != IDOK && command != C_CLEAR)
        return FALSE;
    auto& context = *dataFor<PrefDialog>(h);
    try {
        *context.settings = context.file->change([&](Settings& s) {
            if (command == C_CLEAR)
                s.privacy(s.recent, s.restore, true);
            else
                s.privacy(IsDlgButtonChecked(h, UI_RECENT) == BST_CHECKED,
                          IsDlgButtonChecked(h, UI_RESTORE) == BST_CHECKED, false);
        });
        if (command == IDOK)
            EndDialog(h, command);
        else {
            SetDlgItemTextW(h, C_CLEAR, L"History cleared");
            EnableWindow(GetDlgItem(h, C_CLEAR), FALSE);
            SetFocus(GetDlgItem(h, IDOK));
        }
    } catch (Problem& e) {
        alert(h, e.message);
    }
    return TRUE;
}
LRESULT CALLBACK readonlyProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN && w == 'A' && GetKeyState(VK_CONTROL) < 0) {
        SendMessageW(h, EM_SETSEL, 0, -1);
        return 0;
    }
    if (m == WM_CHAR && w == 1)
        return 0;
    return DefSubclassProc(h, m, w, l);
}
void sizeText(HWND h) {
    RECT r{};
    GetClientRect(h, &r);
    auto scale = [&](int dip) { return MulDiv(dip, GetDpiForWindow(h), 96); };
    int m = scale(14), bw = scale(92), bh = scale(29), y = r.bottom - bh - m;
    MoveWindow(GetDlgItem(h, UI_LABEL), m, m, r.right - m * 2, scale(20), TRUE);
    MoveWindow(GetDlgItem(h, UI_VALUE), m, m + scale(25), std::max(1L, r.right - m * 2),
               std::max(1, y - 2 * m - scale(25)), TRUE);
    MoveWindow(GetDlgItem(h, C_SELECT), m, y, bw, bh, TRUE);
    MoveWindow(GetDlgItem(h, C_COPY), m + bw + scale(8), y, bw, bh, TRUE);
    MoveWindow(GetDlgItem(h, IDOK), r.right - m - bw, y, bw, bh, TRUE);
}
INT_PTR CALLBACK textProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    HWND text = GetDlgItem(h, UI_VALUE);
    switch (msg) {
    case WM_INITDIALOG: {
        auto& page = *reinterpret_cast<const PageText*>(l);
        std::wstring label = L"Page " + std::to_wstring(page.page + 1) + L"  —  Read-only &text";
        SetDlgItemTextW(h, UI_LABEL, label.c_str());
        SendMessageW(text, EM_SETLIMITTEXT, 0x7ffffffe, 0);
        if (!SetWindowTextW(text, page.value.c_str()) ||
            GetWindowTextLengthW(text) != int(page.value.size())) {
            EndDialog(h, -2);
            return TRUE;
        }
        SetWindowSubclass(text, readonlyProc, 1, 0);
        sizeText(h);
        SetFocus(text);
        SendMessageW(text, EM_SETSEL, 0, 0);
        return FALSE;
    }
    case WM_SIZE:
        if (text && w != SIZE_MINIMIZED)
            sizeText(h);
        return TRUE;
    case WM_GETMINMAXINFO: {
        auto limits = reinterpret_cast<MINMAXINFO*>(l);
        limits->ptMinTrackSize = {MulDiv(390, GetDpiForWindow(h), 96), MulDiv(240, GetDpiForWindow(h), 96)};
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case C_SELECT:
            SetFocus(text);
            SendMessageW(text, EM_SETSEL, 0, -1);
            return TRUE;
        case C_COPY: {
            DWORD a{}, b{};
            SendMessageW(text, EM_GETSEL, WPARAM(&a), LPARAM(&b));
            if (a == b)
                SendMessageW(text, EM_SETSEL, 0, -1);
            SendMessageW(text, WM_COPY, 0, 0);
            SetFocus(text);
            return TRUE;
        }
        case IDOK:
        case IDCANCEL:
            EndDialog(h, LOWORD(w));
            return TRUE;
        }
    }
    return FALSE;
}
INT_PTR CALLBACK simpleProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_INITDIALOG && l) {
        const auto& d = *reinterpret_cast<const FileDetails*>(l);
        auto set = [&](int id, const std::wstring& value) {
            SetDlgItemTextW(h, id, value.empty() ? L"Unknown" : value.c_str());
            SetWindowSubclass(GetDlgItem(h, id), readonlyProc, 1, 0);
        };
        const auto& path = d.info.source->path;
        set(UI_FILENAME, nameOf(path));
        set(UI_PATH, path);
        set(UI_FILESIZE, std::to_wstring(d.info.source->size()) + L" bytes");
        set(UI_PAGECOUNT, std::to_wstring(d.info.pages));
        set(UI_TITLE, d.metadata.title);
        set(UI_AUTHOR, d.metadata.author);
        wchar_t size[128]{};
        if (d.known)
            swprintf(size, 128, L"%d   (%.2f × %.2f in, %.1f × %.1f pt)", d.page + 1, d.size.w / 72,
                     d.size.h / 72, d.size.w, d.size.h);
        set(UI_DIMENSIONS, size);
        std::wstring permission = d.info.canCopy ? L"Copy allowed. " : L"Copy restricted. ";
        permission += d.info.canEdit ? L"Editing allowed. " : L"Editing restricted. ";
        permission += !d.info.canPrint       ? L"Printing restricted."
                      : d.info.lowResolution ? L"Low-resolution printing only."
                                             : L"Printing allowed.";
        SetDlgItemTextW(h, UI_PERMISSION, permission.c_str());
        return TRUE;
    }
    if (msg == WM_COMMAND && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) {
        EndDialog(h, LOWORD(w));
        return TRUE;
    }
    return FALSE;
}
// DialogBoxParam owns the modal lifetime. Leave DWLP_USER to each dialog's
// existing state and keep the palette on the caller's stack.
struct DialogContext {
    DLGPROC proc;
    LPARAM data;
    Theme colors;
    PCWSTR systemIcon{};
    void refresh(HWND h) {
        colors = Theme(systemTheme());
        colors.frame(h);
        for (auto child = GetWindow(h, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
            colors.control(child);
        RedrawWindow(h, nullptr, nullptr, RDW_FRAME | RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
};
INT_PTR CALLBACK themedProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    auto* context = reinterpret_cast<DialogContext*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (msg == WM_INITDIALOG) {
        context = reinterpret_cast<DialogContext*>(l);
        SetWindowLongPtrW(h, GWLP_USERDATA, l);
        context->refresh(h);
        return context->proc(h, msg, w, context->data);
    }
    if (!context)
        return FALSE;
    const auto& colors = context->colors;
    switch (msg) {
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
        context->refresh(h);
        break;
    case WM_DRAWITEM:
        if (w == UI_FONT) {
            auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(l);
            bool selected = (item.itemState & ODS_SELECTED) && !(item.itemState & ODS_COMBOBOXEDIT);
            auto r = item.rcItem;
            fill(item.hDC, r, selected ? colors.accent : colors.field);
            auto count = SendMessageW(item.hwndItem, CB_GETLBTEXTLEN, item.itemID, 0);
            wchar_t title[300]{};
            if (count > 0 && count < 300) {
                SendMessageW(item.hwndItem, CB_GETLBTEXT, item.itemID, LPARAM(title));
                int margin = MulDiv(4, GetDpiForWindow(h), 96);
                InflateRect(&r, -margin, 0);
                auto font = HFONT(SendMessageW(item.hwndItem, WM_GETFONT, 0, 0));
                drawLabel(item.hDC, font, selected ? colors.onAccent : colors.text, r, title,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            }
            if (item.itemState & ODS_FOCUS)
                DrawFocusRect(item.hDC, &item.rcItem);
            return TRUE;
        }
        if (w == UI_DIALOG_ICON) {
            auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(l);
            auto r = item.rcItem;
            int side =
                std::min<int>({r.right - r.left, r.bottom - r.top, MulDiv(32, GetDpiForWindow(h), 96)});
            auto resource = context->systemIcon;
            auto icon = HICON(LoadImageW(resource ? nullptr : GetModuleHandleW(nullptr),
                                         resource ? resource : MAKEINTRESOURCEW(APP_ICON), IMAGE_ICON, side,
                                         side, LR_SHARED));
            fill(item.hDC, r, colors.dark ? colors.chrome : GetSysColor(COLOR_BTNFACE));
            if (icon)
                DrawIconEx(item.hDC, (r.left + r.right - side) / 2, (r.top + r.bottom - side) / 2, icon, side,
                           side, 0, nullptr, DI_NORMAL);
            return TRUE;
        }
        break;
    case WM_ERASEBKGND:
    case WM_PRINTCLIENT:
        if (colors.dark) {
            RECT r{};
            GetClientRect(h, &r);
            fill(HDC(w), r, colors.chrome);
            return TRUE;
        }
        break;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLOREDIT: {
        if (!colors.dark)
            break;
        // Read-only edit controls also request WM_CTLCOLORSTATIC.
        wchar_t type[32]{};
        GetClassNameW(HWND(l), type, 32);
        bool edit = !lstrcmpiW(type, WC_EDITW) || !lstrcmpiW(type, WC_COMBOBOXW) || msg == WM_CTLCOLORLISTBOX;
        return INT_PTR(colors.paint(HDC(w), colors.text, edit ? colors.field : colors.chrome));
    }
    }
    return context->proc(h, msg, w, l);
}
INT_PTR dialog(HWND owner, int id, DLGPROC proc, LPARAM data) {
    DialogContext context{proc, data, Theme{}};
    auto result =
        DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(id), owner, themedProc, LPARAM(&context));
    if (result == -1)
        systemError(L"Windows could not show the dialog.");
    return result;
}
INT_PTR CALLBACK printOptions(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_INITDIALOG) {
        auto p = reinterpret_cast<PROPSHEETPAGEW*>(l);
        SetWindowLongPtrW(h, DWLP_USER, p->lParam);
        auto& plan = *dataFor<PrintPlan>(h);
        CheckRadioButton(h, UI_FIT, UI_ACTUAL, plan.actual ? UI_ACTUAL : UI_FIT);
        if (plan.lowResolution)
            SetDlgItemTextW(h, UI_SECURITY,
                            L"This document permits low-resolution printing only (up to 150 dpi).");
        return TRUE;
    }
    if (msg == WM_COMMAND && (LOWORD(w) == UI_ACTUAL || LOWORD(w) == UI_FIT)) {
        dataFor<PrintPlan>(h)->actual = LOWORD(w) == UI_ACTUAL;
        return TRUE;
    }
    return FALSE;
}
} // namespace
void alert(HWND owner, const std::wstring& msg, UINT icon) {
    DialogContext context{alertProc, LPARAM(msg.c_str()), Theme{},
                          icon == MB_ICONINFORMATION ? IDI_INFORMATION : IDI_WARNING};
    auto result = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(D_ALERT), owner, themedProc,
                                  LPARAM(&context));
    if (result < 0)
        MessageBoxW(owner, msg.c_str(), APP_NAME, MB_OK | icon);
}
std::unique_ptr<Password> askPassword(HWND owner, bool retry) {
    auto result = std::make_unique<Password>();
    PasswordDialog data{result.get(), retry};
    if (dialog(owner, D_PASSWORD, passwordProc, LPARAM(&data)) != IDOK)
        return {};
    return result;
}
void showText(HWND owner, const PageText& text) {
    Reservation budget;
    // Reserve room for the Windows edit control, conversion and clipboard.
    if (!budget.acquire(textBytes, 3 * (text.value.size() + 1) * sizeof(wchar_t) + 2048))
        fail(L"The text dialog would exceed the 16 MiB limit for this page.");
    if (dialog(owner, D_TEXT, textProc, LPARAM(&text)) == -2)
        fail(L"Windows could not display all the page text.");
}
void showPreferences(HWND owner, Preferences& prefs, Settings& settings) {
    settings = prefs.load();
    PrefDialog data{&prefs, &settings};
    dialog(owner, D_PREFS, prefsProc, LPARAM(&data));
}
void showInfo(HWND owner, const FileDetails& info) {
    dialog(owner, D_INFO, simpleProc, LPARAM(&info));
}
void simpleDialog(HWND owner, int id) {
    dialog(owner, id, simpleProc, 0);
}
bool editTextDialog(HWND owner, TextSpec& value) {
    StyleDialog data{value};
    if (dialog(owner, D_EDIT_TEXT, styleProc, LPARAM(&data)) != IDOK)
        return false;
    value = std::move(data.spec);
    return true;
}
bool penDialog(HWND owner, COLORREF& color, float& width, bool marker) {
    StyleDialog data{{L"", width, color}, true, marker};
    if (dialog(owner, D_PEN, styleProc, LPARAM(&data)) != IDOK)
        return false;
    width = data.spec.points;
    color = data.spec.color;
    return true;
}
int savePrompt(HWND owner) {
    return int(dialog(owner, D_UNSAVED, decisionProc, 0));
}
bool confirmPageRemoval(HWND owner, int page) {
    auto prompt = L"Delete page " + std::to_wstring(page + 1) +
                  L" from the edited copy?\nYou can undo this change until you close the PDF.";
    return dialog(owner, D_DELETE_PAGE, decisionProc, LPARAM(prompt.c_str())) == IDYES;
}
HDC printDialog(HWND owner, const DocumentInfo& doc, int page, PrintPlan& plan) {
    if (!doc.canPrint)
        fail(L"This document does not permit printing.");
    plan.title = nameOf(doc.source->path);
    plan.lowResolution = doc.lowResolution;
    plan.totalPages = doc.pages;
    PROPSHEETPAGEW scale{sizeof(scale)};
    scale.dwFlags = PSP_USETITLE;
    scale.hInstance = GetModuleHandleW(nullptr);
    scale.pszTemplate = MAKEINTRESOURCEW(D_PRINT);
    scale.pszTitle = L"PDF scaling";
    scale.pfnDlgProc = printOptions;
    scale.lParam = LPARAM(&plan);
    auto tab = CreatePropertySheetPageW(&scale);
    if (!tab)
        systemError(L"Could not create the print options.");
    std::array<PRINTPAGERANGE, 128> ranges{};
    PRINTDLGEXW pd{sizeof(pd)};
    pd.hwndOwner = owner;
    pd.Flags = PD_RETURNDC | PD_NOSELECTION | PD_HIDEPRINTTOFILE | PD_USEDEVMODECOPIESANDCOLLATE;
    pd.nMinPage = 1;
    pd.nMaxPage = doc.pages;
    pd.nCopies = 1;
    pd.nMaxPageRanges = DWORD(ranges.size());
    pd.lpPageRanges = ranges.data();
    pd.nStartPage = START_PAGE_GENERAL;
    pd.nPropertyPages = 1;
    pd.lphPropertyPages = &tab;
    auto result = PrintDlgExW(&pd);
    struct Release {
        PRINTDLGEXW& pd;
        ~Release() {
            if (pd.hDevMode)
                GlobalFree(pd.hDevMode);
            if (pd.hDevNames)
                GlobalFree(pd.hDevNames);
            if (pd.hDC)
                DeleteDC(pd.hDC);
        }
    } release{pd};
    if (FAILED(result))
        fail(L"Windows could not open the print dialog. Check the printer and try again.");
    if (pd.dwResultAction != PD_RESULT_PRINT)
        return nullptr;
    if (!pd.hDC)
        fail(L"Windows could not connect to this printer.");
    if (pd.Flags & PD_CURRENTPAGE)
        plan.ranges = {{page + 1, page + 1}};
    else if (pd.Flags & PD_PAGENUMS) {
        if (pd.nPageRanges > ranges.size())
            fail(L"Too many print ranges.");
        for (unsigned i = 0; i < pd.nPageRanges; ++i)
            plan.ranges.push_back({int(ranges[i].nFromPage), int(ranges[i].nToPage)});
        auto normalized = normalizeRanges(plan.ranges, doc.pages);
        if (!normalized)
            fail(L"Choose page ranges within this document.");
        plan.ranges = std::move(*normalized);
    } else
        plan.ranges = {{1, doc.pages}};
    // PD_USEDEVMODECOPIESANDCOLLATE assigns copy count and collation to the driver.
    plan.copies = 1;
    HDC dc = pd.hDC;
    pd.hDC = nullptr;
    return dc;
}
} // namespace pdf
