#include "worker.h"
#include <cassert>

namespace pdf {
namespace {
int priority(Kind k) {
    switch (k) {
    case Kind::Open:
    case Kind::Close:
    case Kind::Commit:
    case Kind::Revise:
    case Kind::SaveEdit:
    case Kind::Describe:
        return 0;
    case Kind::Navigate:
    case Kind::Measure:
    case Kind::Screen:
        return 1;
    case Kind::Text:
    case Kind::Elements:
    case Kind::Links:
    case Kind::Properties:
    case Kind::Outline:
        return 2;
    case Kind::Search:
    case Kind::PrintSize:
    case Kind::PrintBand:
        return 3;
    case Kind::Prefetch:
        return 4;
    case Kind::Thumbnail:
        return 5;
    }
    return 6;
}
class Sessions {
    Library library;
    std::unique_ptr<Document> current, candidate;
    Id currentId{}, candidateId{};

  public:
    void execute(Answer& a, const Cancel& stop) {
        auto& j = a.job;
        // The UI selects the candidate only after validating its preview. A
        // superseded successful open cannot displace the still-visible PDF.
        if (candidate) {
            if (candidateId == j.keep) {
                current = std::move(candidate);
                currentId = candidateId;
            } else
                candidate.reset();
        }
        if (j.kind == Kind::Close) {
            current.reset();
            currentId = 0;
            return;
        }
        if (j.kind == Kind::Commit)
            return;
        check(stop);
        if (j.kind != Kind::Open && (!current || j.version.document != currentId))
            canceled();
        if (j.kind == Kind::Open || j.kind == Kind::Revise) {
            Id nextId = j.kind == Kind::Open ? j.version.document : j.ticket;
            auto next = j.kind == Kind::Open ? std::make_unique<Document>(j.path, j.password.get())
                                             : current->revised(j.changes, stop);
            check(stop);
            a.info = next->info();
            j.page = std::clamp(j.page, 0, a.info.pages - 1);
            a.size = next->size(j.page);
            auto preview = previewTile(nextId, j.page, a.size, j.tile.rotation, j.tile.width, j.tile.height,
                                       Purpose::Screen);
            a.raster = next->render(preview, stop);
            check(stop);
            candidateId = nextId;
            candidate = std::move(next);
            return;
        }
        switch (j.kind) {
        case Kind::Elements:
            a.elements = current->elements(j.page, stop);
            break;
        case Kind::Describe:
            a.label = current->describe(j.page, j.element);
            break;
        case Kind::SaveEdit:
            if (j.changes.empty())
                copyPdf(*current->info().source, j.path, j.replace, stop);
            else
                current->saveEdited(j.path, j.replace, stop);
            break;
        case Kind::Measure:
        case Kind::PrintSize:
            a.size = current->size(j.page);
            break;
        case Kind::Screen:
        case Kind::Thumbnail:
        case Kind::PrintBand:
        case Kind::Prefetch:
            a.raster = current->render(j.tile, stop);
            break;
        case Kind::Navigate:
            a.size = current->size(j.destination.page);
            a.position = current->resolve(j.destination);
            break;
        case Kind::Links:
            a.links = current->links(j.page);
            break;
        case Kind::Text:
            a.text = current->text(j.page, j.geometry, stop);
            break;
        case Kind::Search:
            a.match = current->find(j.find, stop);
            break;
        case Kind::Outline:
            a.bookmarks = current->children(j.parent);
            break;
        case Kind::Properties:
            a.metadata = current->properties();
            break;
        default:
            break;
        }
    }
};
} // namespace
bool Pending::add(Job job) {
    if (job.kind == Kind::Close || job.kind == Kind::Open)
        clear();
    if (job.kind != Kind::Outline && !job.printJob())
        discard([&](const Job& j) { return j.kind == job.kind; });
    if (size() >= maxJobs) {
        if (!job.printJob() && priority(jobs.back().kind) <= priority(job.kind))
            return false;
        if (jobs.back().printJob())
            return false;
        jobs.pop_back();
    }
    auto where = std::find_if(jobs.begin(), jobs.end(),
                              [&](auto& j) { return priority(j.kind) > priority(job.kind); });
    jobs.insert(where, std::move(job));
    return true;
}
Job Pending::pop() {
    auto job = std::move(jobs.front());
    jobs.pop_front();
    return job;
}
EngineThread::~EngineThread() {
    if (!thread.joinable())
        return;
    {
        std::lock_guard lock(mutex);
        abort = true;
        finish = true;
    }
    wake.notify_one();
    thread.join();
}
void EngineThread::dispatch(Job job) {
    assert(!busy);
    if (!thread.joinable())
        thread = std::thread(&EngineThread::run, this);
    {
        std::lock_guard lock(mutex);
        abort = false;
        busy = true;
        work = std::move(job);
    }
    wake.notify_one();
}
Answer EngineThread::take() {
    std::lock_guard lock(mutex);
    assert(busy && answer);
    busy = false;
    auto value = std::move(*answer);
    answer.reset();
    return value;
}
void EngineThread::run() {
    Sessions sessions;
    for (;;) {
        Answer a;
        {
            std::unique_lock lock(mutex);
            wake.wait(lock, [&] { return finish || work.has_value(); });
            if (finish)
                return;
            a.job = std::move(*work);
            work.reset();
        }
        try {
            sessions.execute(a, [this] { return abort.load(); });
        } catch (PasswordNeeded&) {
            a.passwordNeeded = true;
        } catch (Problem& e) {
            a.error = std::move(e);
        } catch (std::bad_alloc&) {
            a.error = {L"Not enough memory for this operation."};
        } catch (...) {
            a.error = {L"Unable to complete the PDF operation."};
        }
        a.job.password.reset();
        {
            std::lock_guard lock(mutex);
            if (finish)
                return;
            answer.emplace(std::move(a));
        }
        PostMessageW(window, engineDone, 0, 0);
    }
}
FileThread::~FileThread() {
    if (active()) {
        cancel();
        thread.join();
    }
}
void FileThread::cancel() {
    {
        std::lock_guard lock(mutex);
        stop = true;
    }
    wake.notify_all();
}
void FileThread::run(std::function<void(const Cancel&, const Progress&)> task) {
    assert(!active());
    stop = false;
    result = {};
    ++ticket;
    thread = std::thread([this, task = std::move(task)] {
        try {
            task([this] { return stop.load(); },
                 [this](int page, int total) { PostMessageW(window, ioProgress, page, total); });
        } catch (Problem& e) {
            result = std::move(e);
        } catch (...) {
            result = {L"The file or print operation failed."};
        }
        PostMessageW(window, ioDone, 0, 0);
    });
}
void FileThread::save(std::shared_ptr<const Source> source, std::wstring path, bool replace) {
    printing = false;
    run([source = std::move(source), path = std::move(path), replace](const Cancel& stop,
                                                                      const Progress& progress) {
        copyPdf(*source, path, replace, stop, progress);
    });
}
Answer FileThread::request(Job job) {
    std::unique_lock lock(mutex);
    if (stop)
        canceled();
    job.ticket = ticket;
    requested.emplace(std::move(job));
    if (!PostMessageW(window, ioNeedsPage, 0, 0))
        fail(L"Could not request the next print band.");
    wake.wait(lock, [&] { return stop || ready.has_value(); });
    if (stop)
        canceled();
    auto data = std::move(*ready);
    ready.reset();
    if (!data.error.message.empty())
        throw std::move(data.error);
    return data;
}
void FileThread::print(HDC dc, PrintPlan plan) {
    printing = true;
    run([this, dc, plan = std::move(plan)](const Cancel& stop, const Progress& progress) {
        struct DCGuard {
            HDC dc;
            ~DCGuard() { DeleteDC(dc); }
        } guard{dc};
        printDocument(
            dc, plan,
            [this](int page) {
                Job j{Kind::PrintSize};
                j.page = page;
                return request(std::move(j)).size;
            },
            [this](Tile tile) {
                Job j{Kind::PrintBand};
                j.tile = tile;
                return request(std::move(j)).raster;
            },
            stop, progress);
    });
}
std::optional<Job> FileThread::takeRequest() {
    std::lock_guard lock(mutex);
    auto task = std::move(requested);
    requested.reset();
    return task;
}
void FileThread::reply(Answer data) {
    {
        std::lock_guard lock(mutex);
        if (!active() || data.job.ticket != ticket || stop)
            return;
        ready.emplace(std::move(data));
    }
    wake.notify_one();
}
Problem FileThread::take() {
    thread.join();
    ready.reset();
    requested.reset();
    return std::move(result);
}
} // namespace pdf
