#include "ui.h"
#include <windowsx.h>
#include <cwctype>

namespace pdf {
namespace {
bool pressedKey(int code) {
    return (GetKeyState(code) & 0x8000) != 0;
}
} // namespace
bool Window::keyboard(MSG& msg) {
    if (msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN)
        return false;
    auto focus = GetFocus();
    int id = GetDlgCtrlID(focus);
    bool field = id == UI_FIND || id == UI_PAGE || id == UI_ZOOM;
    bool alt = pressedKey(VK_MENU), ctrl = pressedKey(VK_CONTROL), shift = pressedKey(VK_SHIFT);
    int key = int(msg.wParam);
    auto execute = [&](int cmd) {
        SendMessageW(hwnd, WM_COMMAND, cmd, 0);
        return true;
    };
    if (key == VK_TAB && !alt && !ctrl) {
        SendMessageW(hwnd, WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS), 0);
        auto next = GetNextDlgTabItem(hwnd, focus, shift);
        if (next)
            SetFocus(next);
        return true;
    }
    if (key == VK_ESCAPE) {
        escape();
        return true;
    }
    if (key == VK_RETURN && !alt) {
        if (focus == canvas && editEnabled(C_REWRITE))
            return execute(C_REWRITE);
        if (id == UI_FIND)
            return execute(shift ? C_PREV_MATCH : C_NEXT_MATCH);
        if (id == UI_PAGE || id == UI_ZOOM) {
            commitField(id);
            return true;
        }
        if (id == UI_TREE) {
            TVITEMW tv{TVIF_PARAM, TreeView_GetSelection(focus)};
            if (tv.hItem && TreeView_GetItem(focus, &tv) && tree.contains(int(tv.lParam))) {
                auto& dest = tree[int(tv.lParam)].target;
                if (dest.enabled())
                    goDestination(dest);
                else
                    TreeView_Expand(focus, tv.hItem, TVE_TOGGLE);
            }
            return true;
        }
        if (id == UI_LIST) {
            SetFocus(canvas);
            return true;
        }
        wchar_t type[32]{};
        GetClassNameW(focus, type, 32);
        if (!_wcsicmp(type, WC_BUTTONW)) {
            SendMessageW(focus, BM_CLICK, 0, 0);
            return true;
        }
    }
    if (alt && !ctrl) {
        if (key == VK_LEFT)
            return execute(C_BACK);
        if (key == VK_RIGHT)
            return execute(C_FORWARD);
        if (key == VK_RETURN)
            return execute(C_INFO);
        return false;
    }
    if (alt)
        return false;
    if (ctrl) {
        if (field) {
            if (key == 'A') {
                SendMessageW(focus, EM_SETSEL, 0, -1);
                return true;
            }
            if (key == 'C' || key == 'V' || key == 'X' || key == 'Z' || key == 'Y' || key == VK_HOME ||
                key == VK_END || key == VK_LEFT || key == VK_RIGHT)
                return false;
        }
        switch (key) {
        case 'O':
            return execute(C_OPEN);
        case 'N':
            return execute(C_NEW);
        case 'W':
            return execute(C_CLOSE);
        case 'P':
            return execute(C_PRINT);
        case 'S':
            return execute(shift || !editEnabled(C_SAVE_EDIT) ? C_SAVE : C_SAVE_EDIT);
        case 'E':
            return execute(C_EDIT);
        case 'Z':
            return execute(shift ? C_REDO : C_UNDO);
        case 'Y':
            return execute(C_REDO);
        case 'F':
            return execute(C_FIND);
        case 'G':
            return execute(C_GOTO);
        case 'R':
            return execute(shift ? C_CCW : C_CW);
        case '0':
        case VK_NUMPAD0:
            return execute(C_FIT);
        case '1':
        case VK_NUMPAD1:
            return execute(C_ACTUAL);
        case '2':
        case VK_NUMPAD2:
            return execute(C_WIDTH);
        case 'A':
            if (focus == canvas)
                return execute(C_SELECT);
            break;
        case 'C':
            if (focus == canvas)
                return execute(C_COPY);
            break;
        case VK_ADD:
        case VK_OEM_PLUS:
            return execute(C_PLUS);
        case VK_SUBTRACT:
        case VK_OEM_MINUS:
            return execute(C_MINUS);
        case VK_HOME:
            return execute(C_FIRST);
        case VK_END:
            return execute(C_LAST);
        }
        return false;
    }
    switch (key) {
    case VK_DELETE:
        if (focus == canvas && editEnabled(C_REMOVE))
            return execute(C_REMOVE);
        break;
    case VK_F1:
        return execute(C_KEYS);
    case VK_F3:
        return execute(shift ? C_PREV_MATCH : C_NEXT_MATCH);
    case VK_F4:
        return execute(C_SIDEBAR);
    case VK_F5:
        return execute(C_RELOAD);
    case VK_F6:
        if (focus == canvas && editor.active && editor.tool == C_PICK && editEnabled(C_PICK)) {
            cycleObject(shift ? -1 : 1);
            return true;
        }
        return false;
    case VK_F11:
        return execute(C_FULLSCREEN);
    }
    if (!ready() || field || focus == item(UI_TREE) || focus == item(UI_LIST))
        return false;
    if (focus == canvas && editor.active && editor.selected.valid() && key >= VK_LEFT && key <= VK_DOWN) {
        if (editEnabled(C_REMOVE))
            nudgeObject(key, shift);
        return true;
    }
    switch (key) {
    case VK_PRIOR:
    case VK_NEXT: {
        int d = key == VK_PRIOR ? -1 : 1;
        if (layout.opts.continuous)
            scroll(layout.x, layout.y + layout.height * d);
        else
            navigate(layout.page + d, false);
        return true;
    }
    case VK_SPACE:
        if (focus != canvas)
            return false;
        if (layout.opts.continuous)
            scroll(layout.x, layout.y + (shift ? -layout.height : layout.height));
        else
            navigate(layout.page + (shift ? -1 : 1), false);
        return true;
    case VK_UP:
        scroll(layout.x, layout.y - unit(40));
        return true;
    case VK_DOWN:
        scroll(layout.x, layout.y + unit(40));
        return true;
    case VK_LEFT:
        scroll(layout.x - unit(40), layout.y);
        return true;
    case VK_RIGHT:
        scroll(layout.x + unit(40), layout.y);
        return true;
    case VK_HOME:
        scroll(layout.x, 0);
        return true;
    case VK_END:
        scroll(layout.x, layout.maxY());
        return true;
    }
    return false;
}
void Window::commitField(int id) {
    if (!ready())
        return;
    auto value = controlText(item(id));
    if (id == UI_PAGE) {
        auto p = pageNumber(value, doc.pages);
        if (!p) {
            status(L"Enter a page number from 1 to " + std::to_wstring(doc.pages) + L".");
            focusField(id);
            return;
        }
        navigate(*p - 1);
    } else {
        auto zoom = zoomValue(value);
        if (!zoom) {
            status(L"Enter a zoom percentage from 25 to 800.");
            focusField(id);
            return;
        }
        auto options = layout.opts;
        options.fit = Fit::Manual;
        options.zoom = *zoom;
        changeView(options, center());
    }
    SetFocus(canvas);
    syncControls(true);
}
void Window::escape() {
    if (editor.busy()) {
        cancelTask();
        return;
    }
    if (editor.gesture) {
        cancelGesture();
        return;
    }
    if (GetCapture() == canvas) {
        ReleaseCapture();
        clearSelection();
        return;
    }
    if (GetFocus() == item(UI_PAGE) || GetFocus() == item(UI_ZOOM)) {
        SetFocus(canvas);
        syncControls(true);
        return;
    }
    if (phase == Phase::Opening) {
        cancelOpen();
        return;
    }
    if (find.active) {
        cancelSearch(true);
        return;
    }
    if (findBar) {
        showFind(false);
        return;
    }
    if (io.active()) {
        cancelTask();
        return;
    }
    if (selection.valid()) {
        clearSelection();
        return;
    }
    if (editor.active) {
        selectTool(editor.tool == C_PICK && !editor.selected.valid() ? 0 : C_PICK);
        return;
    }
    if (full) {
        fullscreen();
        return;
    }
    if (panel != Panel::Hidden && (GetFocus() == item(UI_TREE) || GetFocus() == item(UI_LIST))) {
        setPanel(Panel::Hidden);
        SetFocus(canvas);
    }
}
void Window::command(int id) {
    if (id >= C_EDIT && id <= C_SAVE_EDIT) {
        if (ready())
            editCommand(id);
        return;
    }
    if (id >= C_RECENT && id < C_RECENT + int(recentPaths.size())) {
        beginOpen(recentPaths[id - C_RECENT]);
        return;
    }
    switch (id) {
    case C_OPEN:
    case UI_OPEN:
        if (phase != Phase::Closing && !io.active() && !editor.busy())
            beginOpen(pickFile(hwnd, false));
        return;
    case C_NEW:
        newWindow();
        return;
    case C_CLOSE:
        close(false);
        return;
    case C_EXIT:
        close(true);
        return;
    case C_CANCEL:
        cancelTask();
        return;
    case C_PREFS: {
        auto old = settings.historyEpoch;
        bool disabled = !settings.recent && !settings.restore;
        showPreferences(hwnd, prefs, settings);
        if (loaded() && disabled && old != settings.historyEpoch && (settings.recent || settings.restore))
            openedEpoch = settings.historyEpoch;
        return;
    }
    case C_CLEAR:
        settings = prefs.change([](Settings& s) { s.privacy(s.recent, s.restore, true); });
        status(L"History cleared.");
        return;
    case C_KEYS:
        simpleDialog(hwnd, D_HELP);
        return;
    case C_ABOUT:
        simpleDialog(hwnd, D_ABOUT);
        return;
    case C_FULLSCREEN:
        if (editor.active && !full && !editor.busy())
            selectTool(0);
        if (ready() || full)
            fullscreen();
        return;
    }
    if (!ready())
        return;
    auto options = layout.opts;
    switch (id) {
    case C_RELOAD:
        if (!io.active())
            beginOpen(doc.source->path, true);
        return;
    case C_SAVE:
        startCopy();
        return;
    case C_PRINT:
        startPrint();
        return;
    case C_INFO:
        enqueue(Job{Kind::Properties});
        return;
    case C_FOLDER:
        openFolder(doc.source->path);
        return;
    case C_PATH:
        if (toClipboard(hwnd, doc.source->path))
            status(L"File path copied.");
        return;
    case C_COPY:
        copySelected();
        return;
    case C_COPY_PAGE:
        requestText(TextUse::CopyPage, layout.page);
        return;
    case C_SELECT:
        requestText(TextUse::SelectPage, layout.page);
        return;
    case C_TEXT:
        requestText(TextUse::ReadPage, layout.page);
        return;
    case C_FIND:
        showFind(true);
        return;
    case C_HIDE_FIND:
        showFind(false);
        return;
    case C_NEXT_MATCH:
    case C_PREV_MATCH:
        search(id == C_PREV_MATCH);
        return;
    case C_PREV:
        navigate(layout.page - 1);
        break;
    case C_NEXT:
        navigate(layout.page + 1);
        break;
    case C_FIRST:
        navigate(0);
        break;
    case C_LAST:
        navigate(doc.pages - 1);
        break;
    case C_GOTO:
        focusField(UI_PAGE);
        return;
    case C_ZOOM:
        focusField(UI_ZOOM);
        return;
    case C_BACK:
    case C_FORWARD:
        goHistory(id == C_FORWARD);
        break;
    case C_PLUS:
    case C_MINUS:
        zoom(id == C_PLUS ? 1 : -1, center());
        break;
    case C_FIT:
    case C_ACTUAL:
    case C_WIDTH:
        options.fit = id == C_FIT ? Fit::Page : id == C_WIDTH ? Fit::Width : Fit::Manual;
        if (id == C_ACTUAL)
            options.zoom = 1;
        {
            int page = layout.page;
            changeView(options, center());
            if (id == C_FIT) {
                layout.jump(page);
                changed();
            }
        }
        break;
    case C_CW:
    case C_CCW:
        options.rotation = (options.rotation + (id == C_CW ? 1 : 3)) & 3;
        changeView(options, center());
        break;
    case C_CONTINUOUS:
    case C_SINGLE:
        options.continuous = id == C_CONTINUOUS;
        changeView(options, center());
        break;
    case C_HAND:
    case C_SELECT_TOOL:
        if (editor.active)
            selectTool(0);
        hand = id == C_HAND;
        clearSelection();
        status(L"");
        break;
    case C_SIDEBAR:
        setPanel(panel == Panel::Hidden ? lastPanel : Panel::Hidden);
        return;
    case C_PAGES:
    case C_OUTLINE:
        setPanel(id == C_PAGES ? Panel::Pages : Panel::Outline);
        return;
    default:
        return;
    }
    if (ready())
        SetFocus(canvas);
}
void Window::fullscreen() {
    if (!full) {
        original.length = sizeof(original);
        GetWindowPlacement(hwnd, &original);
        originalStyle = GetWindowLongPtrW(hwnd, GWL_STYLE);
        MONITORINFO m{sizeof(m)};
        GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &m);
        full = true;
        SetMenu(hwnd, nullptr);
        SetWindowLongPtrW(hwnd, GWL_STYLE, (originalStyle & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
        RECT r = m.rcMonitor;
        SetWindowPos(hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    } else {
        full = false;
        SetWindowLongPtrW(hwnd, GWL_STYLE, originalStyle);
        SetMenu(hwnd, menu);
        SetWindowPlacement(hwnd, &original);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
    placeControls();
    if (loaded())
        SetFocus(canvas);
}
void Window::navigate(int target, bool remember) {
    if (!ready() || target < 0 || target >= doc.pages)
        return;
    ++navigationId;
    if (remember && layout.page != target)
        history.push(layout.anchor(center()));
    if (find.active)
        cancelSearch(true);
    clearSelection();
    if (find.match && find.match->page != target) {
        find.match.reset();
        find.hint.clear();
    }
    layout.jump(target);
    resizeCanvas();
    layout.jump(target);
    message.clear();
    changed(true);
}
void Window::goHistory(bool forward) {
    auto p = history.move(layout.anchor(center()), forward);
    if (!p)
        return;
    navigate(p->page, false);
    layout.restore(*p, center());
    changed();
}
void Window::goDestination(const Destination& dest) {
    if (!ready())
        return;
    if (!dest.url.empty()) {
        if (!validWebAddress(dest.url)) {
            status(L"This address is disabled.");
            return;
        }
        if (INT_PTR(ShellExecuteW(hwnd, L"open", dest.url.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
            alert(hwnd, L"Windows could not open this web link.");
        return;
    }
    if (dest.page < 0 || dest.page >= doc.pages) {
        status(L"This action is unavailable.");
        return;
    }
    clearSelection();
    cancelSearch(true);
    Job j{Kind::Navigate};
    j.destination = dest;
    j.ticket = ++navigationId;
    status(L"");
    enqueue(std::move(j));
}

void Window::setPanel(Panel p) {
    if (!ready())
        return;
    if (engine.active() && running == Kind::Thumbnail)
        engine.cancel();
    panel = p;
    if (p != Panel::Hidden)
        lastPanel = p;
    if (p == Panel::Outline && !outlineReady)
        loadBranch(0);
    placeControls();
    syncControls();
    SetFocus(panel == Panel::Pages                      ? item(UI_LIST)
             : panel == Panel::Outline && !tree.empty() ? item(UI_TREE)
                                                        : canvas);
    pump();
}
void Window::loadBranch(int parent) {
    // Reserve queue capacity for navigation and explicit user operations.
    if (pending.size() >= 2 && pending.has(Kind::Outline)) {
        status(L"Bookmarks are loading. Expand this branch again in a moment.");
        return;
    }
    if (parent) {
        if (!tree.contains(parent) || tree[parent].loaded || tree[parent].waiting)
            return;
        tree[parent].waiting = true;
    } else if (outlineReady)
        return;
    else
        setText(item(UI_NO_TREE), L"Loading bookmarks…");
    Job j{Kind::Outline};
    j.parent = parent;
    enqueue(std::move(j));
}
void Window::addBookmarks(Answer& a) {
    HWND view = item(UI_TREE);
    int parent = a.job.parent;
    HTREEITEM above = TVI_ROOT;
    if (parent) {
        if (!tree.contains(parent))
            return;
        auto& node = tree[parent];
        node.waiting = false;
        node.loaded = true;
        above = node.row;
    } else {
        if (outlineReady)
            return;
        outlineReady = true;
    }
    SendMessageW(view, WM_SETREDRAW, FALSE, 0);
    for (auto& b : a.bookmarks) {
        TVINSERTSTRUCTW insert{};
        insert.hParent = above;
        insert.hInsertAfter = TVI_LAST;
        insert.item.mask = TVIF_TEXT | TVIF_CHILDREN | TVIF_PARAM;
        insert.item.pszText = b.title.data();
        insert.item.cChildren = b.children;
        insert.item.lParam = b.id;
        auto handle = TreeView_InsertItem(view, &insert);
        if (handle)
            tree.emplace(b.id, OutlineRow{handle, std::move(b.target), !b.children});
    }
    SendMessageW(view, WM_SETREDRAW, TRUE, 0);
    if (parent) {
        if (!a.bookmarks.empty())
            TreeView_Expand(view, above, TVE_EXPAND);
        else {
            TVITEMW leaf{TVIF_CHILDREN, above};
            leaf.cChildren = 0;
            TreeView_SetItem(view, &leaf);
        }
    } else {
        setText(item(UI_NO_TREE), L"No bookmarks");
        placeControls();
        if (panel == Panel::Outline && !tree.empty())
            SetFocus(view);
    }
    InvalidateRect(view, nullptr, TRUE);
}
void Window::notify(NMHDR* header) {
    if (!header || header->hwndFrom != item(UI_TREE) || !ready())
        return;
    auto view = header->hwndFrom;
    if (header->code == TVN_ITEMEXPANDINGW) {
        auto event = reinterpret_cast<NMTREEVIEWW*>(header);
        if (event->action & TVE_EXPAND)
            loadBranch(int(event->itemNew.lParam));
    } else if (header->code == NM_CLICK) {
        TVHITTESTINFO hit{};
        GetCursorPos(&hit.pt);
        ScreenToClient(view, &hit.pt);
        if (TreeView_HitTest(view, &hit) && (hit.flags & TVHT_ONITEMLABEL)) {
            TVITEMW row{TVIF_PARAM, hit.hItem};
            if (TreeView_GetItem(view, &row) && tree.contains(int(row.lParam))) {
                auto& dest = tree[int(row.lParam)].target;
                if (dest.enabled())
                    goDestination(dest);
                else
                    TreeView_Expand(view, hit.hItem, TVE_TOGGLE);
            }
        }
    }
}

void Window::requestText(TextUse use, int page) {
    if (!doc.canCopy) {
        status(L"This PDF restricts copying and reading page text.");
        if (use != TextUse::Drag)
            alert(hwnd, message, MB_ICONINFORMATION);
        return;
    }
    if (use != TextUse::Drag)
        clearSelection();
    if (engine.active() && running == Kind::Text)
        engine.cancel();
    Job j{Kind::Text};
    j.page = page;
    j.geometry = use == TextUse::Drag || use == TextUse::SelectPage;
    j.use = use;
    j.ticket = ++textId;
    status(L"Reading page text…");
    enqueue(std::move(j));
}
void Window::selectedText(Answer& a) {
    if (!a.text)
        return;
    auto& s = a.text->value;
    if (std::none_of(s.begin(), s.end(), [](auto c) { return !std::iswspace(c); })) {
        status(L"Page " + std::to_wstring(a.job.page + 1) + L" has no extractable text.");
        return;
    }
    message.clear();
    switch (a.job.use) {
    case TextUse::Drag:
        if (selection.page != a.job.page)
            return;
        selection.data = std::move(a.text);
        adjustSelection();
        break;
    case TextUse::SelectPage:
        selection.page = a.job.page;
        selection.first = 0;
        selection.after = int(s.size());
        selection.data = std::move(a.text);
        SetFocus(canvas);
        redraw();
        break;
    case TextUse::CopyPage:
        if (toClipboard(hwnd, s))
            status(L"Page text copied.");
        break;
    case TextUse::ReadPage:
        showText(hwnd, *a.text);
        break;
    }
    updateStatus();
}
void Window::copySelected() {
    if (!doc.canCopy) {
        status(L"Copying is restricted by this PDF.");
        return;
    }
    if (selection.valid()) {
        auto part = std::wstring_view(selection.data->value)
                        .substr(selection.first, selection.after - selection.first);
        if (toClipboard(hwnd, part))
            status(L"Selection copied.");
    } else if (find.match && !find.match->original.empty()) {
        if (toClipboard(hwnd, find.match->original))
            status(L"Matching text copied.");
    } else
        status(L"Select text first, or use Copy Current Page Text.");
}

void Window::showFind(bool show) {
    findBar = show;
    if (!show)
        cancelSearch(true);
    placeControls();
    syncControls();
    if (show)
        focusField(UI_FIND);
    else
        SetFocus(canvas);
}
void Window::cancelSearch(bool remove) {
    bool was = find.active;
    ++gen.search;
    find.active = false;
    if (engine.active() && running == Kind::Search) {
        stoppingSearch = true;
        engine.cancel();
    }
    pending.discard([](auto& j) { return j.kind == Kind::Search; });
    if (!remove && was)
        find.hint = L"";
    if (remove) {
        if (find.match || !find.hint.empty())
            message.clear();
        find.match.reset();
        find.hint = was ? (stoppingSearch ? L"Canceling…" : L"Search canceled") : L"";
        redraw();
    }
    if (was)
        placeControls();
    updateStatus();
}
void Window::search(bool backwards) {
    auto query = controlText(item(UI_FIND));
    if (!findBar)
        showFind(true);
    if (query.empty()) {
        focusField(UI_FIND);
        return;
    }
    bool exact = IsDlgButtonChecked(hwnd, UI_CASE) == BST_CHECKED;
    cancelSearch(false);
    clearSelection();
    int index = layout.page;
    bool resume = find.match && find.query == query && find.exactCase == exact && find.match->page == index;
    find.offset = resume ? (backwards ? find.match->first : find.match->after) : -1;
    find.boundary = resume ? (backwards ? find.match->first : find.match->after) : -1;
    find.match.reset();
    find.start = find.page = index;
    find.examined = 0;
    find.query = std::move(query);
    find.backwards = backwards;
    find.exactCase = exact;
    find.wrapped = find.incomplete = false;
    find.active = true;
    find.hint = L"Searching…";
    message.clear();
    placeControls();
    redraw();
    nextSearch();
}
void Window::nextSearch() {
    Job job{Kind::Search};
    job.page = find.page;
    job.find = {find.query,
                find.backwards,
                find.exactCase,
                find.page,
                find.examined == 0 ? find.offset : -1,
                find.examined == doc.pages ? find.boundary : -1};
    updateStatus();
    enqueue(std::move(job));
}
void Window::found(Answer& a) {
    if (!find.active)
        return;
    if (a.match) {
        find.active = false;
        int page = a.match->page;
        if (page != layout.page)
            navigate(page, true);
        find.match = std::move(a.match);
        if (!find.match->boxes.empty()) {
            auto b = find.match->boxes.front();
            Point p{(b.left + b.right) * .5, (b.top + b.bottom) * .5};
            auto target = layout.frame(page).device(p, layout.opts.rotation);
            if (target.y < unit(22) || target.y > layout.height - unit(22) || target.x < unit(22) ||
                target.x > layout.width - unit(22)) {
                layout.restore({page, p}, center());
                changed();
            }
        }
        find.hint =
            find.wrapped ? (find.backwards ? L"Wrapped to end" : L"Wrapped to start") : L"Match found";
        if (find.incomplete)
            find.hint += L" (partial search)";
        status(find.hint + L" on page " + std::to_wstring(page + 1) + L".");
    } else {
        ++find.examined;
        if (find.examined < doc.pages || (find.examined == doc.pages && find.boundary >= 0)) {
            find.page += find.backwards ? -1 : 1;
            if (find.page < 0) {
                find.page = doc.pages - 1;
                find.wrapped = true;
            }
            if (find.page >= doc.pages) {
                find.page = 0;
                find.wrapped = true;
            }
            nextSearch();
            return;
        }
        find.active = false;
        find.hint = find.incomplete ? L"Search incomplete" : L"No matches";
        status(find.incomplete ? L"Search incomplete. At least one page could not be searched."
                               : L"No matches in the document's text layer.");
    }
    placeControls();
    syncControls();
    redraw();
}
} // namespace pdf
