#pragma once
#include "engine.h"
#include "printing.h"
#include <condition_variable>
#include <thread>

namespace pdf {
constexpr UINT engineDone = WM_APP + 10, ioDone = WM_APP + 11, ioProgress = WM_APP + 12,
               ioNeedsPage = WM_APP + 13;
enum class Kind {
    Close,
    Open,
    Commit,
    Revise,
    SaveEdit,
    Elements,
    Describe,
    Navigate,
    Measure,
    Screen,
    Links,
    Text,
    Properties,
    Outline,
    Search,
    PrintSize,
    PrintBand,
    Prefetch,
    Thumbnail
};
enum class TextUse { Drag, SelectPage, CopyPage, ReadPage };
struct Job {
    Kind kind = Kind::Close;
    Version version;
    Id keep{}, ticket{};
    int page{}, parent{};
    bool geometry{};
    TextUse use{};
    std::wstring path;
    std::unique_ptr<Password> password;
    Tile tile{};
    FindRequest find;
    Destination destination;
    Revision changes;
    Element element;
    bool replace{};
    bool renderJob() const {
        return kind == Kind::Screen || kind == Kind::Prefetch || kind == Kind::Thumbnail;
    }
    bool printJob() const { return kind == Kind::PrintSize || kind == Kind::PrintBand; }
};
struct Answer {
    Job job;
    Problem error;
    bool passwordNeeded{};
    DocumentInfo info;
    Properties metadata;
    Size size;
    Position position;
    std::unique_ptr<Raster> raster;
    std::unique_ptr<PageText> text;
    std::unique_ptr<Match> match;
    std::vector<Link> links;
    std::vector<Bookmark> bookmarks;
    std::vector<Element> elements;
    TextSpec label;
};
class Pending {
    std::deque<Job> jobs;

  public:
    bool add(Job job);
    void discard(const std::function<bool(const Job&)>& predicate) { std::erase_if(jobs, predicate); }
    void clear() { jobs.clear(); }
    int size() const { return int(jobs.size()); }
    bool has(Kind k) const {
        return std::any_of(jobs.begin(), jobs.end(), [&](auto& j) { return j.kind == k; });
    }
    Job pop();
};
// There is only one outstanding result slot. The UI must take it before the
// next dispatch, including during nested Win32 message loops.
class EngineThread {
    HWND window;
    std::thread thread;
    std::mutex mutex;
    std::condition_variable wake;
    std::atomic<bool> abort{};
    bool finish{}, busy{};
    std::optional<Job> work;
    std::optional<Answer> answer;
    void run();

  public:
    explicit EngineThread(HWND window) : window(window) {}
    ~EngineThread();
    void dispatch(Job job);
    bool active() const { return busy; }
    void cancel() { abort = true; }
    Answer take();
};

class FileThread {
    HWND window;
    std::thread thread;
    std::atomic<bool> stop{};
    std::mutex mutex;
    std::condition_variable wake;
    std::optional<Job> requested;
    std::optional<Answer> ready;
    Problem result;
    Id ticket{};
    bool printing{};
    void run(std::function<void(const Cancel&, const Progress&)> task);
    Answer request(Job job);

  public:
    explicit FileThread(HWND window) : window(window) {}
    ~FileThread();
    bool active() const { return thread.joinable(); }
    bool isPrinting() const { return printing; }
    void cancel();
    void save(std::shared_ptr<const Source> source, std::wstring path, bool replace);
    void print(HDC dc, PrintPlan plan);
    std::optional<Job> takeRequest();
    void reply(Answer data);
    Problem take();
};
} // namespace pdf
