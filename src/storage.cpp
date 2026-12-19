#include "storage.h"
#include <shlobj.h>
#include <array>
#include <cstring>

namespace pdf {
[[noreturn]] void fail(std::wstring message) {
    throw Problem{std::move(message)};
}
[[noreturn]] void canceled() {
    throw Problem{L"Canceled.", true};
}
void check(const Cancel& cancel) {
    if (cancel && cancel())
        canceled();
}
[[noreturn]] void systemError(std::wstring operation, DWORD error) {
    wchar_t buffer[512]{};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0, buffer, 512,
                   nullptr);
    if (*buffer)
        operation += L"\n\n" + std::wstring(buffer);
    else
        operation += L" (Windows error " + std::to_wstring(error) + L")";
    fail(std::move(operation));
}
std::wstring fullPath(const std::wstring& path) {
    if (path.empty() || path.size() >= 32767 || path.find(L"://") != path.npos ||
        path.starts_with(L"\\\\.\\") || path.starts_with(L"\\\\?\\GLOBALROOT"))
        fail(L"Choose a PDF file on a Windows drive or a shared folder.");
    DWORD n = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (!n || n > 32767)
        fail(L"Windows could not resolve the file path.");
    std::wstring out(n, 0);
    DWORD used = GetFullPathNameW(path.c_str(), n, out.data(), nullptr);
    if (!used || used >= n)
        fail(L"Windows could not resolve the file path.");
    out.resize(used);
    return out;
}
Source::Source(const std::wstring& name)
    : file(CreateFileW(name.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                       OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, nullptr)),
      path(name) {
    if (!file)
        systemError(L"Cannot open this file for stable read-only access. Check the path and close any editor "
                    L"writing to it.");
    if (GetFileType(file.get()) != FILE_TYPE_DISK)
        fail(L"Choose a regular PDF file.");
    if (!GetFileInformationByHandle(file.get(), &info))
        systemError(L"Cannot read file information.");
    if (!size())
        fail(L"This file is empty.");
    if (size() > maxFile)
        fail(L"This file exceeds the 2 GiB limit for this version of PDF Viewer.");
}
bool Source::read(uint64_t offset, void* buffer, DWORD length) const noexcept {
    if (offset > size() || length > size() - offset)
        return false;
    if (!length)
        return true;
    std::lock_guard lock(io);
    LARGE_INTEGER position{};
    position.QuadPart = offset;
    DWORD got = 0;
    return SetFilePointerEx(file.get(), position, nullptr, FILE_BEGIN) &&
           ReadFile(file.get(), buffer, length, &got, nullptr) && got == length;
}
bool Source::sameFile(HANDLE other) const {
    FILE_ID_INFO a{}, b{};
    if (GetFileInformationByHandleEx(file.get(), FileIdInfo, &a, sizeof a) &&
        GetFileInformationByHandleEx(other, FileIdInfo, &b, sizeof b))
        return a.VolumeSerialNumber == b.VolumeSerialNumber &&
               !memcmp(&a.FileId, &b.FileId, sizeof(a.FileId));
    BY_HANDLE_FILE_INFORMATION id{};
    if (!GetFileInformationByHandle(other, &id))
        systemError(L"Cannot check the destination's file identity.");
    return id.dwVolumeSerialNumber == info.dwVolumeSerialNumber && id.nFileIndexHigh == info.nFileIndexHigh &&
           id.nFileIndexLow == info.nFileIndexLow;
}

namespace {
void writeAll(HANDLE h, const void* data, DWORD bytes) {
    DWORD wrote = 0;
    if (!WriteFile(h, data, bytes, &wrote, nullptr))
        systemError(L"Cannot write to the destination.");
    if (wrote != bytes)
        fail(L"Windows wrote only part of the copy. Check available disk space.");
}
// The temporary file is created exclusively inside the destination directory.
// Never delete a path that this operation did not successfully create.
class Output {
    std::wstring temp;
    Handle file;
    bool committed{};
    static std::wstring newName(const std::wstring& dest) {
        GUID guid{};
        if (FAILED(CoCreateGuid(&guid)))
            fail(L"Could not prepare a temporary file.");
        wchar_t name[48]{};
        StringFromGUID2(guid, name, 48);
        return dest.substr(0, dest.find_last_of(L"\\/") + 1) + L".pdfview-" + name + L".tmp";
    }

  public:
    explicit Output(const std::wstring& dest)
        : temp(newName(dest)), file(CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                                FILE_ATTRIBUTE_NORMAL, nullptr)) {
        if (!file)
            systemError(L"Cannot create a temporary file in this folder.");
    }
    ~Output() {
        file.close();
        if (!committed)
            DeleteFileW(temp.c_str());
    }
    void write(const void* data, DWORD length) { writeAll(file.get(), data, length); }
    const std::wstring& path() const { return temp; }
    void finish(const std::wstring& path, bool replace, const Cancel& stop = {},
                const std::function<void()>& verify = {}) {
        if (!FlushFileBuffers(file.get()))
            systemError(L"Could not finish writing. Check the free space.");
        file.close();
        check(stop);
        if (verify)
            verify();
        check(stop);
        if (!MoveFileExW(temp.c_str(), path.c_str(),
                         MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0)))
            systemError(L"Could not save the completed file. The destination may be in use.");
        committed = true;
    }
};
// Check the destination twice. A long copy should not replace a different
// version that arrived while the temporary file was being written.
using DestinationStamp = std::array<DWORD, 7>;
std::optional<DestinationStamp> guardDestination(const Source& src, const std::wstring& dest, bool replace) {
    if (!_wcsicmp(src.path.c_str(), dest.c_str()))
        fail(L"Choose a different filename. The source cannot be replaced.");
    const size_t start = dest.starts_with(L"\\\\?\\") ? 4 : 0;
    if (dest.find(L':', start + 2) != dest.npos)
        fail(L"Choose a regular destination file.");
    Handle h(CreateFileW(dest.c_str(), FILE_READ_ATTRIBUTES,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!h) {
        DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND)
            systemError(L"Cannot verify the destination.", error);
        return {};
    }
    if (src.sameFile(h.get()))
        fail(L"The destination refers to the open PDF. Choose a different file.");
    if (!replace)
        fail(L"The destination already exists. Confirm replacement or choose a different name.");
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(h.get(), &info))
        systemError(L"Cannot verify the destination.");
    if (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        fail(L"Choose a file instead of a directory.");
    return DestinationStamp{info.dwVolumeSerialNumber,
                            info.nFileIndexHigh,
                            info.nFileIndexLow,
                            info.nFileSizeHigh,
                            info.nFileSizeLow,
                            info.ftLastWriteTime.dwHighDateTime,
                            info.ftLastWriteTime.dwLowDateTime};
}
} // namespace
void writePdf(const Source& src, const std::wstring& dest, bool replace, const Cancel& stop,
              const std::function<void(const WriteBlock&)>& produce,
              const std::function<void(const std::wstring&)>& validate) {
    auto original = guardDestination(src, dest, replace);
    check(stop);
    Output file(dest);
    uint64_t written = 0;
    produce([&](const void* data, DWORD length) {
        check(stop);
        written += length;
        if (written > maxFile)
            fail(L"The edited PDF would exceed the 2 GiB file limit.");
        file.write(data, length);
    });
    if (!written)
        fail(L"No PDF data was written.");
    file.finish(dest, original.has_value(), stop, [&] {
        if (validate)
            validate(file.path());
        if (guardDestination(src, dest, replace) != original)
            fail(L"The destination changed during the save. Check it and choose another filename.");
    });
}
void copyPdf(const Source& src, const std::wstring& dest, bool replace, const Cancel& stop,
             const Progress& progress) {
    writePdf(src, dest, replace, stop, [&](const WriteBlock& write) {
        constexpr DWORD block = 256 * 1024;
        auto buffer = std::make_unique<unsigned char[]>(block);
        int last = -1;
        for (uint64_t offset = 0; offset < src.size();) {
            check(stop);
            DWORD count = DWORD(std::min<uint64_t>(block, src.size() - offset));
            if (!src.read(offset, buffer.get(), count))
                fail(L"Unable to read the open version of this PDF.");
            write(buffer.get(), count);
            offset += count;
            int pct = int((offset * 100) / src.size());
            if (progress && pct != last) {
                last = pct;
                progress(pct, 100);
            }
        }
    });
}

int Settings::remembered(const std::wstring& path) const {
    if (restore)
        for (auto& e : entries)
            if (!_wcsicmp(path.c_str(), e.path.c_str()))
                return e.page;
    return 0;
}
void Settings::remember(const std::wstring& path, int page) {
    if ((!recent && !restore) || path.empty() || path.size() > 32000)
        return;
    std::erase_if(entries, [&](auto& e) { return !_wcsicmp(e.path.c_str(), path.c_str()); });
    entries.insert(entries.begin(), {path, restore ? std::clamp(page, 0, maxPages - 1) : 0});
    if (entries.size() > 20)
        entries.resize(20);
}
void Settings::privacy(bool show, bool resume, bool clear) {
    if (clear || show != recent || resume != restore)
        ++historyEpoch;
    recent = show;
    restore = resume;
    if (clear || (!show && !resume))
        entries.clear();
    if (!restore)
        for (auto& e : entries)
            e.page = 0;
}
namespace {
constexpr size_t maxSettings = 65536;
constexpr uint32_t schema = 0x31564450; // PDV1, little-endian.
struct Header {
    uint32_t magic, checksum, flags, count;
    RECT bounds;
    double zoom;
    uint64_t epoch;
};
static_assert(sizeof(Header) == 48);
uint32_t checksum(const std::vector<unsigned char>& buf) {
    uint32_t sum = 2166136261u;
    for (size_t i = 8; i < buf.size(); ++i)
        sum = (sum ^ buf[i]) * 16777619u;
    return sum;
}
std::vector<unsigned char> encode(Settings& s) {
    std::vector<unsigned char> data(sizeof(Header));
    auto append = [&](const void* p, size_t n) {
        auto pos = data.size();
        data.resize(pos + n);
        memcpy(data.data() + pos, p, n);
    };
    unsigned flags =
        s.maximized | (s.continuous << 1) | (s.recent << 2) | (s.restore << 3) | (unsigned(s.fit) << 4);
    Header header{schema, 0, flags, 0, s.bounds, s.zoom, s.historyEpoch};
    if (s.restore || s.recent) {
        for (auto& e : s.entries) {
            if (header.count == 20 || e.path.size() > 32000 ||
                data.size() + 8 + e.path.size() * 2 > maxSettings)
                break;
            uint32_t len = uint32_t(e.path.size()), page = s.restore ? e.page : 0;
            append(&len, 4);
            append(&page, 4);
            append(e.path.data(), len * 2);
            ++header.count;
        }
    }
    s.entries.resize(header.count);
    memcpy(data.data(), &header, sizeof(header));
    header.checksum = checksum(data);
    memcpy(data.data(), &header, sizeof(header));
    return data;
}
Settings decode(const std::vector<unsigned char>& data) {
    if (data.size() < sizeof(Header))
        return {};
    Header h{};
    memcpy(&h, data.data(), sizeof(h));
    if (h.magic != schema || h.checksum != checksum(data) || h.count > 20 || (h.flags >> 4) > 2 ||
        !(h.zoom >= .25 && h.zoom <= 8) || (h.count && !(h.flags & 12)))
        return {};
    Settings s;
    s.maximized = h.flags & 1;
    s.continuous = h.flags & 2;
    s.recent = h.flags & 4;
    s.restore = h.flags & 8;
    s.fit = Fit(h.flags >> 4);
    s.zoom = h.zoom;
    s.bounds = h.bounds;
    s.historyEpoch = h.epoch;
    for (auto v : {h.bounds.left, h.bounds.top, h.bounds.right, h.bounds.bottom})
        if (v < -1000000 || v > 1000000)
            return {};
    size_t pos = sizeof(Header);
    for (uint32_t i = 0; i < h.count; ++i) {
        if (data.size() - pos < 8)
            return {};
        uint32_t n{}, page{};
        memcpy(&n, data.data() + pos, 4);
        memcpy(&page, data.data() + pos + 4, 4);
        pos += 8;
        if (!n || n > 32000 || n * 2 > data.size() - pos || page >= maxPages || (page && !s.restore))
            return {};
        std::wstring name(n, 0);
        memcpy(name.data(), data.data() + pos, n * 2);
        if (name.find(L'\0') != name.npos)
            return {};
        pos += n * 2;
        s.entries.push_back({std::move(name), int(page)});
    }
    return pos == data.size() ? s : Settings{};
}
} // namespace
Preferences::Preferences() {
    wchar_t local[32768]{};
    auto n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, DWORD(std::size(local)));
    if (n && n < std::size(local)) {
        file = std::wstring(local, n) + L"\\LightweightPDFViewer\\settings.dat";
        return;
    }
    PWSTR folder{};
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &folder))) {
        file = std::wstring(folder) + L"\\LightweightPDFViewer\\settings.dat";
        CoTaskMemFree(folder);
    }
}
Settings Preferences::load() const noexcept {
    try {
        Handle h(CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                             OPEN_EXISTING, 0, nullptr));
        LARGE_INTEGER length{};
        if (!h || !GetFileSizeEx(h.get(), &length) || length.QuadPart <= 0 ||
            length.QuadPart > int64_t(maxSettings))
            return {};
        std::vector<unsigned char> bytes(size_t(length.QuadPart));
        DWORD n{};
        if (!ReadFile(h.get(), bytes.data(), DWORD(bytes.size()), &n, nullptr) || n != bytes.size())
            return {};
        return decode(bytes);
    } catch (...) {
        return {};
    }
}
Settings Preferences::change(const std::function<void(Settings&)>& update) const {
    if (file.empty())
        fail(L"Windows could not locate your settings folder.");
    Handle mutex(CreateMutexW(nullptr, FALSE, L"Local\\LightweightPDFViewer.Settings.v1"));
    DWORD wait = mutex ? WaitForSingleObject(mutex.get(), 2000) : WAIT_FAILED;
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED)
        fail(L"Settings are in use by another window.");
    struct Unlock {
        HANDLE h;
        ~Unlock() { ReleaseMutex(h); }
    } unlock{mutex.get()};
    auto settings = load();
    update(settings);
    auto data = encode(settings);
    auto directory = file.substr(0, file.find_last_of(L"\\/"));
    if (!CreateDirectoryW(directory.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        systemError(L"Cannot create the settings folder.");
    Output output(file);
    output.write(data.data(), DWORD(data.size()));
    output.finish(file, true);
    return settings;
}
} // namespace pdf
