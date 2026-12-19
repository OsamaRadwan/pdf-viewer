#pragma once
#include "storage.h"
#include "edits.h"
#include <array>

namespace pdf {
// All native PDF handles stay on the engine thread.
class Library {
  public:
    Library();
    Library(const Library&) = delete;
    ~Library();
};
struct PasswordNeeded {};
struct Password {
    std::array<wchar_t, 257> wide{};
    std::array<char, 1025> utf8{};
    Password() = default;
    Password(const Password&) = delete;
    void clear() noexcept;
    ~Password() { clear(); }
};
struct DocumentInfo {
    std::shared_ptr<const Source> source;
    int pages{};
    bool canCopy{}, canPrint{}, lowResolution{}, hasForms{}, canEdit{};
};
struct Properties {
    std::wstring title, author;
};
struct Destination {
    int page = -1;
    std::optional<double> x, y;
    std::wstring url;
    bool enabled() const { return page >= 0 || !url.empty(); }
};
struct Link {
    Box area;
    Destination target;
};
struct Bookmark {
    int id;
    std::wstring title;
    bool children;
    Destination target;
};
struct PageText {
    Reservation bytes;
    int page{};
    std::wstring value;
    std::vector<Box> boxes;
    std::vector<int> indices;
    int nearest(Point uv, int width, int height, double tolerance) const;
};
struct FindRequest {
    std::wstring query;
    bool backwards{}, exactCase{};
    int page{}, offset = -1;
    // A resumed search looks only on the unvisited side of the starting match.
    int boundary = -1;
};
struct Match {
    Reservation bytes;
    int page{}, first{}, after{};
    std::wstring original;
    std::vector<Box> boxes;
};
class Document {
    struct Impl;
    std::unique_ptr<Impl> impl;
    Document(std::shared_ptr<const Source> source, Password* password);
    std::unique_ptr<PageText> readText(int page, bool geometry, bool search, const Cancel& stop);

  public:
    Document(const std::wstring& path, Password* password = nullptr);
    ~Document();
    Document(const Document&) = delete;
    const DocumentInfo& info() const;
    Size size(int page);
    std::unique_ptr<Raster> render(Tile tile, const Cancel& stop = {});
    std::unique_ptr<PageText> text(int page, bool geometry, const Cancel& stop = {});
    std::unique_ptr<Match> find(const FindRequest& request, const Cancel& stop = {});
    std::vector<Link> links(int page);
    std::vector<Bookmark> children(int parent);
    Position resolve(const Destination& dest);
    Properties properties() const;
    std::vector<Element> elements(int page, const Cancel& stop = {});
    TextSpec describe(int page, const Element& element);
    std::unique_ptr<Document> revised(const Revision& changes, const Cancel& stop = {}) const;
    void saveEdited(const std::wstring& path, bool replace, const Cancel& stop = {});
};
Tile previewTile(Id id, int page, Size points, int rotation, int maxW, int maxH, Purpose purpose);
} // namespace pdf
