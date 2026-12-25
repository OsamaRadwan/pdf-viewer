#include "storage.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <utility>

namespace pdf {
[[noreturn]] void fail(std::wstring message) {
    throw Problem{std::move(message), false};
}
[[noreturn]] void canceled() {
    throw Problem{L"Canceled.", true};
}
void check(const Cancel& stop) {
    if (stop && stop())
        canceled();
}
namespace {
[[noreturn]] void ioError(std::wstring message) {
    int error = errno;
    fail(std::move(message) + L"\n" + QString::fromLocal8Bit(strerror(error)).toStdWString());
}
struct File {
    int fd;
    explicit File(int value) : fd(value) {}
    File(const File&) = delete;
    ~File() {
        if (fd >= 0)
            ::close(fd);
    }
    int release() { return std::exchange(fd, -1); }
};
bool same(const struct stat& a, const struct stat& b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}
bool unmodified(const struct stat& a, const struct stat& b) {
    return same(a, b) && a.st_size == b.st_size && a.st_mtim.tv_sec == b.st_mtim.tv_sec &&
           a.st_mtim.tv_nsec == b.st_mtim.tv_nsec;
}
QByteArray encoded(const std::wstring& path) {
    return QFile::encodeName(QString::fromStdWString(path));
}
} // namespace
std::wstring fullPath(const std::wstring& path) {
    if (path.empty() || path.find(L'\0') != std::wstring::npos)
        fail(L"Choose a file.");
    return QFileInfo(QString::fromStdWString(path)).absoluteFilePath().toStdWString();
}
Source::Source(const std::wstring& name) : path(fullPath(name)) {
    File input(::open(encoded(path).constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    if (input.fd < 0 || fstat(input.fd, &opened))
        ioError(L"Could not open the PDF.");
    if (!S_ISREG(opened.st_mode))
        fail(L"Select a regular file.");
    if (opened.st_size <= 0)
        fail(L"This PDF is empty.");
    if (size() > maxFile)
        fail(L"This file exceeds the 2 GiB limit.");
    fd = input.release();
}
Source::~Source() {
    ::close(fd);
}
bool Source::sameFile(const struct stat& info) const {
    return same(opened, info);
}
bool Source::unchanged() const {
    struct stat now {};
    return !fstat(fd, &now) && unmodified(opened, now);
}
bool Source::read(uint64_t offset, void* buffer, size_t length) const noexcept {
    if (offset > size() || length > size() - offset || !unchanged())
        return false;
    auto p = static_cast<char*>(buffer);
    while (length) {
        auto n = ::pread(fd, p, length, off_t(offset));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        p += n;
        offset += n;
        length -= size_t(n);
    }
    return unchanged();
}

void writePdf(const Source& src, const std::wstring& dest, bool replace, const Cancel& stop,
              const std::function<void(const WriteBlock&)>& produce,
              const std::function<void(const std::wstring&)>& validate) {
    check(stop);
    auto target = fullPath(dest);
    if (target == src.path)
        fail(L"Choose a different file. The original PDF stays unchanged.");
    QFileInfo info(QString::fromStdWString(target));
    auto leaf = QFile::encodeName(info.fileName());
    auto folder = QFile::encodeName(info.absolutePath());
    File dir(::open(folder.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (dir.fd < 0)
        ioError(L"Could not open the destination folder.");
    auto inspect = [&](struct stat& file) {
        if (fstatat(dir.fd, leaf.constData(), &file, AT_SYMLINK_NOFOLLOW) == 0) {
            if (src.sameFile(file) || !S_ISREG(file.st_mode))
                fail(L"Choose a separate file, not the original PDF or a link.");
            return true;
        }
        if (errno != ENOENT)
            ioError(L"Could not check the destination.");
        return false;
    };
    struct stat original {};
    bool exists = inspect(original);
    if (exists && !replace)
        fail(L"The destination already exists. Choose another name.");

    // Keep all writes private and in the destination directory. No PDF bytes enter
    // the visible destination until the complete document has been checked.
    QByteArray temp(".pdfviewer-");
    temp += QByteArray::number(QRandomGenerator::system()->generate64(), 16);
    File file(openat(dir.fd, temp.constData(), O_RDWR | O_CLOEXEC | O_CREAT | O_EXCL | O_NOFOLLOW, 0600));
    if (file.fd < 0)
        ioError(L"Could not create the temporary PDF.");
    struct Pending {
        int dir;
        const char* name;
        ~Pending() {
            if (name)
                unlinkat(dir, name, 0);
        }
    } pending{dir.fd, temp.constData()};
    uint64_t written = 0;
    produce([&](const void* data, size_t size) {
        if (size > maxFile - written)
            fail(L"The edited copy exceeds the 2 GiB limit.");
        auto p = static_cast<const char*>(data);
        while (size) {
            check(stop);
            auto n = ::write(file.fd, p, std::min(size, MiB));
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                ioError(L"Could not write the copy.");
            p += n;
            written += n;
            size -= size_t(n);
        }
    });
    if (!written || fsync(file.fd))
        fail(L"Could not finish writing the copy. Check available space.");
    struct stat complete {};
    if (fstat(file.fd, &complete) || uint64_t(complete.st_size) != written)
        fail(L"The written file has an unexpected size.");
    if (validate)
        validate((QStringLiteral("/proc/self/fd/") + QString::number(file.fd)).toStdWString());
    check(stop);
    struct stat current {
    }, staged{}, destinationFolder{}, heldFolder{};
    if (!src.unchanged() || fstatat(dir.fd, temp.constData(), &staged, AT_SYMLINK_NOFOLLOW) ||
        !unmodified(complete, staged) || stat(folder.constData(), &destinationFolder) ||
        fstat(dir.fd, &heldFolder) || !same(destinationFolder, heldFolder) || inspect(current) != exists ||
        (exists && !unmodified(original, current)))
        fail(L"A file changed while saving. Review the original and the destination and try again.");
    if (::close(file.release()))
        ioError(L"Could not close the copy.");
    // NOREPLACE also protects against a file appearing after the last check.
    if (renameat2(dir.fd, temp.constData(), dir.fd, leaf.constData(), exists ? 0 : RENAME_NOREPLACE))
        ioError(L"Could not put the finished copy in place.");
    pending.name = nullptr;
    fsync(dir.fd);
}
void copyPdf(const Source& src, const std::wstring& dest, bool replace, const Cancel& stop,
             const Progress& progress) {
    writePdf(src, dest, replace, stop, [&](const WriteBlock& write) {
        std::vector<char> block(MiB);
        for (uint64_t pos = 0; pos < src.size();) {
            check(stop);
            auto n = size_t(std::min<uint64_t>(block.size(), src.size() - pos));
            if (!src.read(pos, block.data(), n))
                fail(L"Could not read the entire original PDF.");
            write(block.data(), n);
            pos += n;
            if (progress)
                progress(int(pos * 100 / src.size()), 100);
        }
    });
}
} // namespace pdf
