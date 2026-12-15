#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pdf {
using Id = uint64_t;
using Cancel = std::function<bool()>;
constexpr size_t MiB = 1024 * 1024;
constexpr size_t pageBudget = 64 * MiB, thumbBudget = 8 * MiB;
constexpr size_t textBudget = 16 * MiB, flightBudget = 16 * MiB;
constexpr uint64_t maxFile = 2ull * 1024 * MiB;
constexpr int tileSize = 512, maxPages = 1'000'000;
constexpr int maxJobs = 8;
enum class Phase { Empty, Opening, Password, Ready, Closing, Failed };
enum class Fit { Manual, Page, Width };
enum class Purpose { Screen, Thumbnail, Print };
struct Version {
    Id document{}, view{}, search{};
    bool accepts(const Version& other, bool checkView, bool checkSearch) const {
        return document == other.document && (!checkView || view == other.view) &&
               (!checkSearch || search == other.search);
    }
};

struct Size {
    double w = 612, h = 792; // PDF points after intrinsic rotation and crop.
    bool valid() const;
    Size turned(int rotation) const { return (rotation & 1) ? Size{h, w} : *this; }
};
struct Point {
    double x = 0, y = 0;
};
struct Box {
    float left{}, top{}, right{}, bottom{};
};
struct Position {
    int page{};
    Point uv{};
};
struct Region {
    int x{}, y{}, w{}, h{};
    bool operator==(const Region&) const = default;
};
struct Tile {
    Id doc{};
    int page{}, width{}, height{}, rotation{};
    Region clip{};
    Purpose use = Purpose::Screen;
    bool operator==(const Tile&) const = default;
    size_t bytes() const;
};

class Budget {
    size_t limit;
    std::atomic<size_t> used{}, peak{};

  public:
    explicit Budget(size_t limit) : limit(limit) {}
    bool take(size_t bytes);
    void give(size_t bytes) { used -= bytes; }
    size_t current() const { return used; }
    size_t highWater() const { return peak; }
};
extern Budget rasterFlight, textBytes;
struct Reservation {
    Budget* pool{};
    size_t amount{};
    Reservation() = default;
    Reservation(const Reservation&) = delete;
    ~Reservation() { reset(); }
    bool acquire(Budget& from, size_t size);
    void reset();
};
struct Raster {
    Tile tile;
    Reservation active;
    std::unique_ptr<uint32_t[]> pixels;
    static std::unique_ptr<Raster> make(Tile tile);
};
class Cache {
    size_t limit, bytes = 0;
    std::list<std::unique_ptr<Raster>> items;

  public:
    explicit Cache(size_t capacity) : limit(capacity) {}
    size_t size() const { return bytes; }
    void clear() {
        items.clear();
        bytes = 0;
    }
    const Raster* get(const Tile& key);
    bool put(std::unique_ptr<Raster> item);
    const auto& entries() const { return items; }
};

struct ViewOptions {
    Fit fit = Fit::Page;
    double zoom = 1;
    int rotation = 0;
    int dpi = 96;
    bool continuous = true;
};
struct PageFrame {
    double left{}, top{};
    int width{}, height{};
    double zoom{};
    Point device(Point uv, int rotation) const;
    Point unscaled(Point at, int rotation) const;
    bool contains(Point p) const;
};
struct Geometry {
    Size points;
    bool known{}, failed{};
};
class Layout {
    struct Row {
        double top{};
        int width{}, height{};
        double zoom{};
    };
    std::vector<Row> rows;
    std::vector<Geometry> sizes;
    double totalW{}, totalH{};

  public:
    ViewOptions opts;
    int width = 1, height = 1, page = 0;
    double x{}, y{};
    int count() const { return int(sizes.size()); }
    const Geometry& geometry(int i) const { return sizes.at(i); }
    void reset(int n, int initial, Size points);
    void setSize(int index, Size points, bool failed = false);
    void reflow();
    void scroll(double sx, double sy);
    double maxX() const { return std::max(0., totalW - width); }
    double maxY() const { return std::max(0., totalH - height); }
    int atY(double py) const;
    int hit(Point p) const;
    PageFrame frame(int i) const;
    Position anchor(Point at) const;
    void restore(Position pos, Point at);
    void jump(int i);
    std::pair<int, int> visible() const;
    std::vector<Tile> tiles(Id doc, int i, int edge = tileSize) const;
};
class History {
    std::deque<Position> previous, next;
    static void add(std::deque<Position>& list, Position p);

  public:
    bool canBack() const { return !previous.empty(); }
    bool canForward() const { return !next.empty(); }
    void push(Position p) {
        add(previous, p);
        next.clear();
    }
    std::optional<Position> move(Position current, bool forward);
    void clear() {
        previous.clear();
        next.clear();
    }
};
struct Range {
    int first, last;
    bool operator==(const Range&) const = default;
};
std::optional<int> pageNumber(std::wstring_view value, int pages);
std::optional<double> zoomValue(std::wstring_view value);
std::optional<std::vector<Range>> normalizeRanges(std::vector<Range> ranges, int pages);
std::optional<std::vector<Range>> parseRanges(std::wstring_view value, int pages);
Point rotate(Point p, int turns);
Box rotate(Box box, int turns);
bool validWebAddress(std::wstring_view value);
std::wstring nameOf(std::wstring_view path);
} // namespace pdf
