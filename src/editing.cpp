#include "ui.h"

namespace pdf {
void Window::updateDraftTitle() {
    if (!loaded())
        return;
    std::wstring title = editor.dirty() ? L"* " : L"";
    title += nameOf(doc.source->path);
    if (!editor.past.empty())
        title += L" (edited copy)";
    setText(hwnd, title + L" — " + APP_NAME);
}
bool Window::guardEdits(Leave action, const std::wstring& path) {
    if (editor.busy()) {
        if (editor.task == EditTask::Save && (action == Leave::Close || action == Leave::Exit))
            editor.afterSave = action;
        else
            status(L"Please finish or cancel the edit first.");
        return false;
    }
    if (!editor.dirty())
        return true;
    if (GetCapture() == canvas)
        ReleaseCapture();
    int answer = savePrompt(hwnd);
    if (answer == IDYES)
        saveDraft(action, path);
    // Discard only after the next document has opened successfully.
    return answer == IDNO;
}
void Window::saveDraft(Leave action, const std::wstring& path) {
    if (!ready() || io.active() || editor.busy())
        return;
    auto file = nameOf(doc.source->path);
    auto suggested = editor.savedPath.empty() ? file.substr(0, file.find_last_of(L'.')) + L" - Edited.pdf"
                                              : nameOf(editor.savedPath);
    auto target = pickFile(hwnd, true, suggested);
    if (!target.empty())
        saveDraftTo(fullPath(target), action, path);
}
void Window::saveDraftTo(std::wstring target, Leave action, const std::wstring& path) {
    if (!ready() || io.active() || editor.busy() || !doc.canEdit)
        return;
    cancelGesture();
    Job job{Kind::SaveEdit};
    job.path = std::move(target);
    job.changes = editor.past;
    job.replace = GetFileAttributesW(job.path.c_str()) != INVALID_FILE_ATTRIBUTES;
    editor.afterSave = action;
    editor.nextPath = path;
    editor.task = EditTask::Save;
    enqueue(std::move(job));
    placeControls();
    syncControls();
}
bool Window::editEnabled(int id) const {
    if (!ready() || !doc.canEdit || io.active() || editor.busy())
        return false;
    switch (id) {
    case C_REWRITE:
    case C_REMOVE:
        return editor.active && editor.selected.valid() && editor.selectedPage >= 0 &&
               (id == C_REMOVE || !editor.selected.image);
    case C_ROTATE_PAGE:
        return true;
    case C_DELETE_PAGE:
        return doc.pages > 1;
    case C_UNDO:
        return !editor.past.empty();
    case C_REDO:
        return !editor.future.empty();
    case C_SAVE_EDIT:
        return !editor.past.empty() || editor.dirty();
    default:
        return true;
    }
}
std::wstring Window::editHint() const {
    if (editor.tool == C_ADD_TEXT)
        return L"Click the page to place a line of text.";
    if (editor.tool == C_HIGHLIGHT)
        return L"Drag a rectangle over the area to highlight.";
    if (editor.tool == C_INK)
        return L"Drag to draw. Choose Style to change the pen.";
    if (editor.selected.valid())
        return editor.selected.image
                   ? L"Image selected. Drag to move or press Delete to remove."
                   : L"Text selected. Press Enter to edit, drag to move or Delete to remove.";
    return L"Double-click text to edit. Drag to move or press F6 to select an object.";
}
void Window::selectTool(int tool) {
    cancelGesture();
    clearSelection();
    waitingClick = -1;
    hand = false;
    hoverText.clear();
    message.clear();
    editor.active = tool != 0;
    editor.tool = tool;
    editor.selected = editor.hover = {};
    if (full && tool)
        fullscreen();
    placeControls();
    syncControls();
    SetFocus(canvas);
    redraw();
    if (tool == C_PICK)
        requestElements(layout.page);
}
void Window::editCommand(int id) {
    if (!editEnabled(id)) {
        if (!doc.canEdit)
            status(L"This PDF is signed or protected. Editing is unavailable.");
        else if (id == C_SAVE_EDIT && !editor.busy())
            startCopy();
        return;
    }
    if (id == C_EDIT) {
        selectTool(editor.active ? 0 : C_PICK);
        return;
    }
    if (id == C_PICK || id == C_ADD_TEXT || id == C_INK || id == C_HIGHLIGHT) {
        selectTool(id);
        return;
    }
    SetFocus(canvas);
    cancelGesture();
    switch (id) {
    case C_REWRITE: {
        Job job{Kind::Describe};
        job.page = editor.selectedPage;
        job.element = editor.selected;
        editor.task = EditTask::Inspect;
        enqueue(std::move(job));
        syncControls();
        break;
    }
    case C_REMOVE:
        revise({EditKind::Remove, editor.selectedPage, editor.selected});
        break;
    case C_STYLE: {
        bool marker = editor.active && editor.tool == C_HIGHLIGHT;
        auto& color = marker ? editor.marker : editor.ink;
        if (penDialog(hwnd, color, editor.width, marker))
            selectTool(marker ? C_HIGHLIGHT : C_INK);
        break;
    }
    case C_ROTATE_PAGE:
        revise({EditKind::Rotate, layout.page});
        break;
    case C_DELETE_PAGE: {
        int page = layout.page;
        if (confirmPageRemoval(hwnd, page))
            revise({EditKind::DeletePage, page});
        break;
    }
    case C_UNDO:
    case C_REDO: {
        auto past = editor.past, future = editor.future;
        auto& from = id == C_UNDO ? past : future;
        auto& to = id == C_UNDO ? future : past;
        int page = from.back()->page;
        to.push_back(from.back());
        from.pop_back();
        applyRevision(std::move(past), std::move(future), page);
        break;
    }
    case C_SAVE_EDIT:
        saveDraft();
        break;
    }
}
void Window::revise(Edit change) {
    if (editor.past.size() + editor.pendingMarks.size() >= maxEdits) {
        alert(hwnd, L"This draft has reached 512 edits. Save and reopen the edited copy to keep working.");
        return;
    }
    int page = change.page;
    bool mark = change.kind == EditKind::Ink || change.kind == EditKind::Highlight;
    if (editor.busy() && (!editor.drawing() || !mark || taskCancel))
        return;
    auto next = std::make_shared<const Edit>(std::move(change));
    if (mark) {
        editor.pendingMarks.push_back(next);
        if (editor.busy()) {
            redraw();
            return;
        }
    }
    auto past = editor.past;
    past.push_back(std::move(next));
    applyRevision(std::move(past), {}, page);
}
void Window::applyRevision(Revision past, Revision future, int page) {
    if (!ready() || !doc.canEdit || editor.busy() || io.active())
        return;
    if (editor.pendingMarks.empty())
        cancelGesture();
    cancelSearch(true);
    clearSelection();
    ++navigationId;
    waitingClick = -1;
    Job job{Kind::Revise};
    job.ticket = ++nextId;
    job.changes = std::move(past);
    job.page = page;
    job.tile.width = std::clamp(layout.width - unit(32), 128, 1024);
    job.tile.height = std::clamp(layout.height - unit(32), 128, 1024);
    job.tile.rotation = layout.opts.rotation;
    editor.nextFuture = std::move(future);
    editor.task = EditTask::Revise;
    if (engine.active() &&
        (running == Kind::Prefetch || running == Kind::Screen || running == Kind::Thumbnail))
        engine.cancel();
    enqueue(std::move(job));
    placeControls();
    syncControls();
}
void Window::editAnswer(Answer& a) {
    auto& job = a.job;
    if (job.kind == Kind::Elements) {
        if (job.ticket != editor.request)
            return;
        editor.requestedPage = -1;
        if (!editor.active || editor.tool != C_PICK)
            return;
        editor.objectsPage = job.page;
        editor.objects = std::move(a.elements);
        editor.hover = {};
        if (editor.selected.valid() && editor.selectedPage == job.page) {
            auto match = std::find_if(editor.objects.begin(), editor.objects.end(), [&](auto& item) {
                return item.index == editor.selected.index && item.image == editor.selected.image &&
                       std::abs(item.bounds.left - editor.selected.bounds.left) < .0001 &&
                       std::abs(item.bounds.top - editor.selected.bounds.top) < .0001;
            });
            editor.selected = match == editor.objects.end() ? Element{} : *match;
            syncControls();
        }
        if (!a.error.message.empty()) {
            cancelGesture();
            status(a.error.message);
        } else if (editor.selectStep && job.page == layout.page) {
            cycleObject(editor.selectStep);
        } else if (editor.waitingPick && editor.gesture && editor.gesture->page == job.page)
            beginPick();
        redraw();
        return;
    }
    editor.task = EditTask::None;
    if (taskCancel && job.kind != Kind::SaveEdit) {
        a.error = {L"Canceled.", true};
        if (job.kind == Kind::Revise)
            enqueue(Job{Kind::Commit});
    }
    taskCancel = false;
    auto leave = editor.afterSave;
    editor.afterSave = Leave::Stay;
    if (!a.error.message.empty() || a.passwordNeeded || (job.kind == Kind::Revise && !a.raster)) {
        editor.pendingMarks.clear();
        cancelGesture();
        editor.nextFuture.clear();
        placeControls();
        syncControls();
        if (a.error.canceled)
            status(L"Canceled. Your draft is unchanged.");
        else {
            status(L"The draft is unchanged.");
            alert(hwnd, a.error.message.empty() ? L"Could not preview this change." : a.error.message);
        }
        return;
    }
    if (job.kind == Kind::Describe) {
        syncControls();
        auto value = a.label;
        if (editTextDialog(hwnd, value) &&
            (value.text != a.label.text || value.face != a.label.face || value.color != a.label.color ||
             std::abs(value.points - a.label.points) > .0001f)) {
            Edit edit{EditKind::Text, job.page, job.element};
            edit.label = std::move(value);
            revise(std::move(edit));
        }
        return;
    }
    if (job.kind == Kind::SaveEdit) {
        editor.saved = editor.head();
        editor.savedPath = std::move(job.path);
        updateDraftTitle();
        status(L"Saved " + nameOf(editor.savedPath) + L". The original is unchanged.");
        placeControls();
        syncControls();
        if (leave == Leave::Close || leave == Leave::Exit)
            close(leave == Leave::Exit);
        else if (leave == Leave::Open || leave == Leave::Reload)
            beginOpen(editor.nextPath, leave == Leave::Reload);
        return;
    }

    // Construct any potentially large replacement layout before publishing
    // the candidate. Preserve measured geometry for ordinary edits.
    bool pageCountChanged = doc.pages != a.info.pages;
    auto previous = layout.anchor(center());
    bool undo = job.changes.size() < editor.past.size();
    bool redo = !undo && editor.nextFuture.size() < editor.future.size() && !editor.future.empty() &&
                !job.changes.empty() && job.changes.back() == editor.future.back();
    auto operation = undo ? editor.past.back() : job.changes.back();
    if (pageCountChanged) {
        Layout next;
        next.opts = layout.opts;
        next.width = layout.width;
        next.height = layout.height;
        next.reset(a.info.pages, job.page, a.size);
        layout = std::move(next);
        history.clear();
    } else {
        layout.setSize(job.page, a.size);
        layout.reflow();
        if (operation->kind == EditKind::Rotate && previous.page == job.page)
            previous.uv = rotate(previous.uv, undo ? -1 : 1);
    }
    pending.clear();
    pages.clear();
    thumbs.clear();
    badPages.clear();
    badThumbs.clear();
    links.clear();
    tree.clear();
    TreeView_DeleteAllItems(item(UI_TREE));
    outlineReady = false;
    clearSelection();
    cancelSearch(true);
    doc = std::move(a.info);
    gen = {job.ticket, 1, 1};
    if (!editor.pendingMarks.empty()) {
        size_t applied = std::min(job.changes.size() - editor.past.size(), editor.pendingMarks.size());
        editor.pendingMarks.erase(editor.pendingMarks.begin(), editor.pendingMarks.begin() + applied);
    }
    editor.past = std::move(job.changes);
    editor.future = std::move(editor.nextFuture);
    editor.objects.clear();
    editor.objectsPage = editor.requestedPage = -1;
    editor.selected = editor.hover = {};
    if (editor.active && editor.tool == C_PICK && operation->kind == EditKind::Move) {
        editor.selectedPage = job.page;
        editor.selected = operation->target;
        if (!undo) {
            float dx = float(operation->to.x - operation->from.x);
            float dy = float(operation->to.y - operation->from.y);
            auto& b = editor.selected.bounds;
            b.left += dx;
            b.right += dx;
            b.top += dy;
            b.bottom += dy;
        }
    }
    hoverText.clear();
    hoverPage = waitingClick = -1;
    prefetched = renderPending = false;
    enqueue(Job{Kind::Commit});
    pages.put(std::move(a.raster));
    updateDraftTitle();
    if (pageCountChanged) {
        if (acc)
            for (int index : namedThumbs)
                acc->ClearHwndProps(item(UI_LIST), OBJID_CLIENT, index + 1, &PROPID_ACC_NAME, 1);
        namedThumbs.clear();
        SendMessageW(item(UI_LIST), LB_SETCOUNT, doc.pages, 0);
    }
    InvalidateRect(item(UI_LIST), nullptr, FALSE);
    placeControls();
    auto [first, last] = layout.visible();
    if (pageCountChanged || job.page < first || job.page > last)
        layout.jump(job.page);
    else
        layout.restore(previous, center());
    changed();
    if (!editor.pendingMarks.empty()) {
        // Pen-up can be followed by another stroke before the previous
        // preview has finished. Batch them without merging their undo steps.
        Revision next = editor.past;
        next.insert(next.end(), editor.pendingMarks.begin(), editor.pendingMarks.end());
        applyRevision(std::move(next), {}, editor.pendingMarks.back()->page);
        return;
    }
    if (panel == Panel::Outline)
        loadBranch(0);
    if (editor.active && editor.tool == C_PICK)
        requestElements(job.page);
    if (undo || redo)
        status(undo ? L"Change undone." : L"Change redone.");
    else if (operation->kind == EditKind::Rotate)
        status(L"Page rotated clockwise. Save As to keep the change.");
    else if (operation->kind == EditKind::DeletePage)
        status(L"Page removed. Press Ctrl+Z to restore it.");
    else if (operation->kind == EditKind::Remove)
        status(L"Object removed. Removal is not secure redaction.");
    else
        status(L"");
    SetFocus(canvas);
}
} // namespace pdf
