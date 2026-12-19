#include "ui.h"

namespace pdf {
void Window::saveState(bool saveWindow) {
    try {
        if (!saveWindow && (!loaded() || (!settings.recent && !settings.restore)))
            return;
        WINDOWPLACEMENT wp{sizeof(wp)};
        if (full)
            wp = original;
        else
            GetWindowPlacement(hwnd, &wp);
        settings = prefs.change([&](Settings& s) {
            // Clearing history in another window must also invalidate older writers.
            if (loaded() && openedEpoch == s.historyEpoch)
                s.remember(doc.source->path, layout.page);
            if (saveWindow) {
                s.bounds = wp.rcNormalPosition;
                s.maximized = wp.showCmd == SW_SHOWMAXIMIZED || (wp.flags & WPF_RESTORETOMAXIMIZED);
                s.fit = layout.opts.fit;
                s.zoom = layout.opts.zoom;
                s.continuous = layout.opts.continuous;
            }
        });
    } catch (const Problem&) {
        status(L"Could not save preferences.");
    }
}
void Window::beginOpen(std::wstring path, bool fromReload) {
    if (path.empty() || phase == Phase::Closing)
        return;
    if (io.active()) {
        status(L"Wait for the file operation to finish or cancel it first.");
        return;
    }
    auto resolved = fullPath(path);
    if (!guardEdits(fromReload ? Leave::Reload : Leave::Open, resolved))
        return;
    if (GetCapture() == canvas)
        ReleaseCapture();
    cancelGesture();
    editor.requestedPage = -1;
    editor.request = ++nextId;
    cancelSearch(false);
    if (engine.active())
        engine.cancel();
    pending.clear();
    for (auto& [id, node] : tree)
        node.waiting = false;
    ++textId;
    ++navigationId;
    openingId = ++nextId;
    openingPath = std::move(resolved);
    reload = fromReload && loaded();
    settings = prefs.load();
    openingPage = reload ? layout.page : settings.remembered(openingPath);
    if (loaded() && !reload && settings.restore && !_wcsicmp(openingPath.c_str(), doc.source->path.c_str()))
        openingPage = layout.page;
    retry = false;
    cancelPending = false;
    openWith({});
}
void Window::openWith(std::unique_ptr<Password> pass) {
    phase = Phase::Opening;
    message.clear();
    Job job{Kind::Open};
    job.password = std::move(pass);
    job.path = openingPath;
    job.version.document = openingId;
    job.page = openingPage;
    RECT r{};
    GetClientRect(hwnd, &r);
    job.tile.rotation = reload ? layout.opts.rotation : 0;
    job.tile.width = std::clamp(int(r.right) - sideW - unit(32), 128, 1024);
    job.tile.height = std::clamp(int(r.bottom) - top - statusH - unit(32), 128, 1024);
    placeControls();
    syncControls();
    enqueue(std::move(job));
}
void Window::cancelOpen() {
    if (phase != Phase::Opening && phase != Phase::Password)
        return;
    openingId = ++nextId;
    openingPath.clear();
    pending.clear();
    if (engine.active())
        engine.cancel();
    cancelPending = true;
    phase = loaded() ? Phase::Ready : Phase::Empty;
    Job job{Kind::Commit};
    job.ticket = openingId;
    enqueue(std::move(job));
    placeControls();
    syncControls();
}
void Window::openAnswer(Answer& a) {
    if (a.job.version.document != openingId || phase != Phase::Opening)
        return;
    if (a.passwordNeeded) {
        phase = Phase::Password;
        updateStatus();
        auto pass = askPassword(hwnd, retry);
        if (!pass) {
            cancelOpen();
            return;
        }
        retry = true;
        openWith(std::move(pass));
        return;
    }
    if (!a.error.message.empty() || !a.raster) {
        phase = loaded() ? Phase::Ready : Phase::Failed;
        openingPath.clear();
        status(loaded() ? L"Open failed. The previous document is still open." : L"Could not open the PDF.");
        placeControls();
        syncControls();
        if (ready() && panel == Panel::Outline && !outlineReady)
            loadBranch(0);
        SetFocus(loaded() ? canvas : item(UI_OPEN));
        if (!a.error.canceled)
            alert(hwnd, a.error.message.empty() ? L"Could not render the first page." : a.error.message);
        return;
    }
    Layout next;
    next.opts = layout.opts;
    if (!reload)
        next.opts.rotation = 0;
    next.width = layout.width;
    next.height = layout.height;
    next.reset(a.info.pages, a.job.page, a.size);
    Position previous = layout.anchor(center());
    bool preserve = reload && previous.page == a.job.page;
    auto reopenPanel = panel;
    saveState(false);
    resetDocument();
    panel = reopenPanel;
    layout = std::move(next);
    doc = std::move(a.info);
    gen = {openingId, 1, 1};
    openingPath.clear();
    openedEpoch = settings.historyEpoch;
    phase = Phase::Ready;
    pages.put(std::move(a.raster));
    setText(hwnd, nameOf(doc.source->path) + L" — " + APP_NAME);
    SendMessageW(item(UI_LIST), LB_SETCOUNT, doc.pages, 0);
    placeControls();
    if (preserve)
        layout.restore(previous, center());
    else
        layout.jump(a.job.page);
    SetFocus(canvas);
    syncControls(true);
    changed();
    enqueue(Job{Kind::Commit});
    if (panel == Panel::Outline)
        loadBranch(0);
    if (settings.recent || settings.restore)
        saveState(false);
}
void Window::resetDocument() {
    editor = {};
    pending.clear();
    cancelSearch(true);
    clearSelection();
    history.clear();
    links.clear();
    tree.clear();
    outlineReady = false;
    if (acc)
        for (int index : namedThumbs)
            acc->ClearHwndProps(item(UI_LIST), OBJID_CLIENT, index + 1, &PROPID_ACC_NAME, 1);
    namedThumbs.clear();
    TreeView_DeleteAllItems(item(UI_TREE));
    SendMessageW(item(UI_LIST), LB_SETCOUNT, 0, 0);
    SetWindowTextW(item(UI_NO_TREE), L"No bookmarks");
    pages.clear();
    thumbs.clear();
    badThumbs.clear();
    badPages.clear();
    doc = {};
    gen = {};
    layout.reset(0, 0, {});
    hoverText.clear();
    message.clear();
    hoverPage = waitingClick = -1;
    panel = Panel::Hidden;
    prefetched = renderPending = moving = false;
    edge = tileSize;
    findBar = false;
    find = {};
    changingEdit = true;
    SetWindowTextW(item(UI_FIND), L"");
    SendMessageW(item(UI_CASE), BM_SETCHECK, BST_UNCHECKED, 0);
    changingEdit = false;
    KillTimer(hwnd, settleTimer);
}
void Window::close(bool exit) {
    if (phase != Phase::Closing && !guardEdits(exit ? Leave::Exit : Leave::Close))
        return;
    closingApp = closingApp || exit;
    if (phase == Phase::Closing)
        return;
    if (!loaded() && !engine.active() && !pending.size() && !io.active()) {
        if (closingApp) {
            saveState(true);
            DestroyWindow(hwnd);
        }
        return;
    }
    saveState(closingApp);
    if (GetCapture() == canvas)
        ReleaseCapture();
    phase = Phase::Closing;
    ++openingId;
    ++gen.search;
    ++gen.view;
    ++textId;
    ++navigationId;
    find.active = false;
    taskCancel = cancelPending = false;
    engineClosed = false;
    pending.clear();
    if (engine.active())
        engine.cancel();
    if (io.active())
        io.cancel();
    placeControls();
    syncControls();
    enqueue(Job{Kind::Close});
}
void Window::closeFinished() {
    if (phase != Phase::Closing || !engineClosed || io.active())
        return;
    resetDocument();
    if (closingApp) {
        DestroyWindow(hwnd);
        return;
    }
    phase = Phase::Empty;
    if (full)
        fullscreen();
    layout.opts.rotation = 0;
    setText(hwnd, APP_NAME);
    placeControls();
    syncControls(true);
    SetFocus(item(UI_OPEN));
}
void Window::cancelTask() {
    if (editor.busy()) {
        if (engine.active() &&
            (running == Kind::Revise || running == Kind::SaveEdit || running == Kind::Describe)) {
            taskCancel = true;
            engine.cancel();
        } else {
            pending.discard([](auto& j) {
                return j.kind == Kind::Revise || j.kind == Kind::SaveEdit || j.kind == Kind::Describe;
            });
            editor.task = EditTask::None;
            editor.nextFuture.clear();
            editor.pendingMarks.clear();
            cancelGesture();
            status(L"Canceled. Your draft is unchanged.");
        }
        editor.afterSave = Leave::Stay;
        placeControls();
        syncControls();
        return;
    }
    if (phase == Phase::Opening) {
        cancelOpen();
        return;
    }
    if (io.active()) {
        taskCancel = true;
        io.cancel();
        pending.discard([](auto& j) { return j.printJob(); });
        if (engine.active() && (running == Kind::PrintBand || running == Kind::PrintSize))
            engine.cancel();
        syncControls();
    } else if (find.active)
        cancelSearch(true);
}
void Window::startCopy() {
    if (!ready() || io.active() || editor.busy())
        return;
    if (!editor.past.empty() || editor.dirty()) {
        saveDraft();
        return;
    }
    auto file = nameOf(doc.source->path);
    auto path = pickFile(hwnd, true, file.substr(0, file.find_last_of(L'.')) + L" - Copy.pdf");
    if (path.empty())
        return;
    auto target = fullPath(path);
    bool replace = GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES;
    ioStatus = L"Saving copy…";
    io.save(doc.source, std::move(target), replace);
    placeControls();
    syncControls();
}
void Window::startPrint() {
    if (!ready() || io.active() || editor.busy())
        return;
    PrintPlan plan;
    auto dc = printDialog(hwnd, doc, layout.page, plan);
    if (!dc)
        return;
    ioStatus = L"Starting print job…";
    try {
        io.print(dc, std::move(plan));
    } catch (...) {
        DeleteDC(dc);
        throw;
    }
    placeControls();
    syncControls();
}
void Window::finishIo() {
    if (!io.active())
        return;
    auto result = io.take();
    taskCancel = false;
    if (phase == Phase::Closing) {
        closeFinished();
        return;
    }
    if (result.message.empty())
        status(io.isPrinting() ? L"Print job submitted." : L"Copy saved.");
    else if (result.canceled)
        status(io.isPrinting() ? L"Canceled. Pages already sent to the printer may still print."
                               : L"Copy canceled.");
    else {
        status(io.isPrinting() ? L"Print failed." : L"Could not save the copy.");
        alert(hwnd, result.message);
    }
    placeControls();
    syncControls();
    pump();
}

void Window::enqueue(Job job) {
    if (job.kind != Kind::Open)
        job.version = gen;
    bool printing = job.printJob();
    auto kind = job.kind;
    int parent = job.parent;
    if (!pending.add(std::move(job))) {
        if (kind == Kind::Revise || kind == Kind::SaveEdit || kind == Kind::Describe) {
            editor.task = EditTask::None;
            editor.nextFuture.clear();
            editor.pendingMarks.clear();
        }
        if (kind == Kind::Elements) {
            editor.requestedPage = -1;
            cancelGesture();
        }
        if (printing)
            io.cancel();
        if (kind == Kind::Outline && tree.contains(parent))
            tree[parent].waiting = false;
        if (kind == Kind::Search) {
            find.active = false;
            find.hint = L"Search incomplete";
            placeControls();
        }
        status(L"The viewer is busy. Try this command again.");
    }
    pump();
}
std::optional<Job> Window::visibleJob() {
    auto [first, last] = layout.visible();
    size_t demand = 0;
    for (int i = first; i <= last; ++i) {
        if (badPages.contains(i) || layout.geometry(i).failed)
            continue;
        if (!layout.geometry(i).known) {
            Job j{Kind::Measure};
            j.page = i;
            j.version = gen;
            return j;
        }
        for (auto key : layout.tiles(gen.document, i, edge)) {
            demand += key.bytes();
            if (demand > pageBudget) {
                status(L"The visible area exceeds the page cache limit. Reduce the window size.");
                return {};
            }
            if (!pages.get(key)) {
                Job j{Kind::Screen};
                j.tile = key;
                j.page = i;
                j.version = gen;
                return j;
            }
        }
    }
    return {};
}
std::optional<Job> Window::backgroundJob() {
    if (moving || io.active() || find.active)
        return {};
    if (!prefetched && pages.size() + tileSize * tileSize * 4 <= pageBudget) {
        auto [first, last] = layout.visible();
        int i = last + 1 < doc.pages ? last + 1 : first - 1;
        if (i >= 0 && !badPages.contains(i) && !layout.geometry(i).failed) {
            if (!layout.geometry(i).known) {
                Job job{Kind::Measure};
                job.page = i;
                job.version = gen;
                return job;
            }
            auto f = layout.frame(i);
            Tile tile{gen.document,
                      i,
                      f.width,
                      f.height,
                      layout.opts.rotation,
                      {0, 0, std::min(edge, f.width), std::min(edge, f.height)}};
            prefetched = true;
            if (!pages.get(tile)) {
                Job job{Kind::Prefetch};
                job.tile = tile;
                job.page = i;
                job.version = gen;
                return job;
            }
        }
        prefetched = true;
    }
    if (panel != Panel::Pages)
        return {};
    auto list = item(UI_LIST);
    RECT r{};
    GetClientRect(list, &r);
    int row = int(SendMessageW(list, LB_GETITEMHEIGHT, 0, 0));
    if (row <= 0 || r.bottom <= 0 || r.right <= 0)
        return {};
    int first = std::max(0, int(SendMessageW(list, LB_GETTOPINDEX, 0, 0)));
    int last = std::min(doc.pages - 1, first + (int(r.bottom) + row - 1) / row);
    int w = std::max(1, std::min(unit(125), int(r.right) - unit(35)));
    int h = std::max(1, row - unit(30) - unit(13));
    size_t demand = 0;
    for (int i = first; i <= last; ++i) {
        if (badThumbs.contains(i) || layout.geometry(i).failed)
            continue;
        if (!layout.geometry(i).known) {
            Job job{Kind::Measure};
            job.page = i;
            job.version = gen;
            return job;
        }
        auto t = previewTile(gen.document, i, layout.geometry(i).points, layout.opts.rotation, w, h,
                             Purpose::Thumbnail);
        demand += t.bytes();
        if (demand > thumbBudget)
            break;
        if (!thumbs.get(t)) {
            Job job{Kind::Thumbnail};
            job.tile = t;
            job.page = i;
            job.version = gen;
            return job;
        }
    }
    return {};
}
void Window::pump() {
    if (engine.active() || !IsWindow(hwnd))
        return;
    std::optional<Job> next;
    if (ready() && !pending.has(Kind::Commit) && !pending.has(Kind::Navigate) && !editor.busy()) {
        next = visibleJob();
        bool now = next.has_value();
        if (renderPending != now) {
            renderPending = now;
            updateStatus();
        }
    }
    if (!next && pending.size())
        next = pending.pop();
    if (!next && ready())
        next = backgroundJob();
    if (!next)
        return;
    running = next->kind;
    next->keep = gen.document;
    engine.dispatch(std::move(*next));
}
void Window::completed() {
    if (!engine.active())
        return;
    auto a = engine.take();
    auto& j = a.job;
    if (j.kind == Kind::Search && stoppingSearch) {
        stoppingSearch = false;
        if (find.hint == L"Canceling…")
            find.hint = L"Search canceled";
        updateStatus();
    }
    try {
        if (j.kind == Kind::Close) {
            engineClosed = true;
            closeFinished();
        } else if (phase == Phase::Closing) {
        } else if (j.kind == Kind::Commit) {
            if (cancelPending && j.ticket == openingId) {
                cancelPending = false;
                status(L"Open canceled.");
                placeControls();
                syncControls();
                if (ready() && panel == Panel::Outline && !outlineReady)
                    loadBranch(0);
                SetFocus(loaded() ? canvas : item(UI_OPEN));
            }
        } else if (j.kind == Kind::Open)
            openAnswer(a);
        else if (j.printJob())
            io.reply(std::move(a));
        else if (ready() && gen.document == j.version.document &&
                 (j.kind == Kind::Revise || j.kind == Kind::SaveEdit || j.kind == Kind::Elements ||
                  j.kind == Kind::Describe))
            editAnswer(a);
        else if (ready() &&
                 gen.accepts(j.version, j.renderJob() || j.kind == Kind::Measure || j.kind == Kind::Links,
                             j.kind == Kind::Search) &&
                 (j.kind != Kind::Text || j.ticket == textId) &&
                 (j.kind != Kind::Navigate || j.ticket == navigationId)) {
            if (!a.error.message.empty()) {
                if (!a.error.canceled)
                    onFailure(a);
            } else
                onJob(a);
        }
    } catch (const Problem& e) {
        if (!e.canceled)
            alert(hwnd, e.message);
    } catch (const std::bad_alloc&) {
        if (j.kind == Kind::Revise || j.kind == Kind::SaveEdit || j.kind == Kind::Describe) {
            editor.task = EditTask::None;
            editor.nextFuture.clear();
            editor.pendingMarks.clear();
            taskCancel = false;
            placeControls();
            syncControls();
        }
        pages.clear();
        thumbs.clear();
        clearSelection();
        cancelSearch(true);
        if (j.kind == Kind::Open) {
            phase = loaded() ? Phase::Ready : Phase::Failed;
            enqueue(Job{Kind::Commit});
        }
        status(L"Not enough memory to complete this operation.");
    }
    pump();
}
void Window::onFailure(Answer& a) {
    auto& j = a.job;
    switch (j.kind) {
    case Kind::Measure:
        layout.setSize(j.page, layout.geometry(j.page).points, true);
        redraw();
        break;
    case Kind::Screen:
        if (edge > 128) {
            prefetched = true;
            edge /= 2;
            pages.clear();
        } else {
            badPages.insert(j.page);
            redraw();
        }
        break;
    case Kind::Thumbnail:
        badThumbs.insert(j.page);
        InvalidateRect(item(UI_LIST), nullptr, FALSE);
        return;
    case Kind::Prefetch:
        return;
    case Kind::Search:
        find.incomplete = true;
        found(a);
        return;
    case Kind::Links:
        links[j.page] = {};
        return;
    case Kind::Outline:
        if (j.parent)
            tree[j.parent].waiting = false;
        break;
    default:
        break;
    }
    status(a.error.message);
    if (j.kind == Kind::Text && j.use != TextUse::Drag)
        alert(hwnd, a.error.message);
}
void Window::onJob(Answer& a) {
    auto& j = a.job;
    switch (j.kind) {
    case Kind::Measure: {
        auto pos = layout.anchor(center());
        auto estimate = layout.geometry(j.page).points;
        layout.setSize(j.page, a.size);
        if (estimate.w != a.size.w || estimate.h != a.size.h) {
            layout.reflow();
            resizeCanvas();
            layout.restore(pos, center());
            changed();
        }
        if (panel == Panel::Pages)
            InvalidateRect(item(UI_LIST), nullptr, FALSE);
        break;
    }
    case Kind::Screen:
    case Kind::Prefetch: {
        auto key = a.raster->tile;
        pages.put(std::move(a.raster));
        if (j.kind == Kind::Screen) {
            auto f = layout.frame(key.page);
            int x = int(f.left) + key.clip.x, y = int(f.top) + key.clip.y;
            RECT r{x, y, x + key.clip.w, y + key.clip.h};
            InvalidateRect(canvas, &r, FALSE);
        }
        break;
    }
    case Kind::Thumbnail:
        if (panel == Panel::Pages) {
            thumbs.put(std::move(a.raster));
            RECT r{};
            if (SendMessageW(item(UI_LIST), LB_GETITEMRECT, j.page, LPARAM(&r)) != LB_ERR)
                InvalidateRect(item(UI_LIST), &r, FALSE);
        }
        break;
    case Kind::Links: {
        if (links.size() >= 5)
            links.erase(links.begin());
        links[j.page] = std::move(a.links);
        if (waitingClick == j.page && !panning) {
            waitingClick = -1;
            if (auto link = linkAt(j.page, clickAt))
                goDestination(link->target);
        }
        if (hoverPage == j.page && !panning && !selection.dragging)
            updateHover(lastMouse);
        break;
    }
    case Kind::Navigate: {
        auto pos = a.position;
        history.push(layout.anchor(center()));
        layout.setSize(pos.page, a.size);
        layout.reflow();
        layout.jump(pos.page);
        resizeCanvas();
        if (j.destination.y || j.destination.x) {
            auto f = layout.frame(pos.page);
            auto at = f.device(pos.uv, layout.opts.rotation);
            layout.scroll(j.destination.x ? layout.x + at.x - unit(16) : layout.x,
                          j.destination.y ? layout.y + at.y - unit(16) : layout.y);
        }
        layout.page = pos.page;
        changed();
        break;
    }
    case Kind::Text:
        selectedText(a);
        break;
    case Kind::Search:
        found(a);
        break;
    case Kind::Outline:
        addBookmarks(a);
        break;
    case Kind::Properties: {
        auto geo = layout.geometry(layout.page);
        showInfo(hwnd, {doc, std::move(a.metadata), geo.points, layout.page, geo.known && !geo.failed});
        break;
    }
    default:
        break;
    }
}
} // namespace pdf
