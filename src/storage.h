#pragma once
#include "core.h"
#include <windows.h>
#include <mutex>

namespace pdf {
struct Problem {
    std::wstring message;
    bool canceled{};
};
[[noreturn]] void fail(std::wstring message);
[[noreturn]] void canceled();
[[noreturn]] void systemError(std::wstring operation, DWORD error = GetLastError());
void check(const Cancel& cancel);
std::wstring fullPath(const std::wstring& path);

class Handle {
    HANDLE h;

  public:
    explicit Handle(HANDLE h = INVALID_HANDLE_VALUE) : h(h) {}
    ~Handle() { close(); }
    Handle(const Handle&) = delete;
    void close() {
        if (*this)
            CloseHandle(h);
        h = INVALID_HANDLE_VALUE;
    }
    HANDLE get() const { return h; }
    explicit operator bool() const { return h && h != INVALID_HANDLE_VALUE; }
};

class Source {
    Handle file;
    BY_HANDLE_FILE_INFORMATION info{};
    mutable std::mutex io;

  public:
    const std::wstring path;
    explicit Source(const std::wstring& name);
    Source(const Source&) = delete;
    uint64_t size() const { return (uint64_t(info.nFileSizeHigh) << 32) | info.nFileSizeLow; }
    bool read(uint64_t offset, void* buffer, DWORD size) const noexcept;
    bool sameFile(HANDLE handle) const;
};
using Progress = std::function<void(int, int)>;
using WriteBlock = std::function<void(const void*, DWORD)>;
void writePdf(const Source& src, const std::wstring& dest, bool replace, const Cancel& stop,
              const std::function<void(const WriteBlock&)>& produce,
              const std::function<void(const std::wstring&)>& validate = {});
void copyPdf(const Source& src, const std::wstring& dest, bool replace, const Cancel& stop = {},
             const Progress& progress = {});

struct Recent {
    std::wstring path;
    int page{};
};
struct Settings {
    RECT bounds{};
    bool maximized{}, continuous = true, recent{}, restore{};
    Fit fit = Fit::Page;
    double zoom = 1;
    uint64_t historyEpoch{};
    std::vector<Recent> entries;
    int remembered(const std::wstring& path) const;
    void remember(const std::wstring& path, int page);
    void privacy(bool show, bool resume, bool clear);
};
class Preferences {
    std::wstring file;

  public:
    Preferences();
    explicit Preferences(std::wstring path) : file(std::move(path)) {}
    Settings load() const noexcept;
    Settings change(const std::function<void(Settings&)>& update) const;
};
} // namespace pdf
