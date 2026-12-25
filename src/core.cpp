#include "core.h"
#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#else
#include <climits>
#include <stdexcept>
#include <QUrl>
#endif
#include <limits>
#include <cwctype>

namespace pdf {
Budget rasterFlight(flightBudget), textBytes(textBudget);
bool Size::valid() const {
    return std::isfinite(w) && std::isfinite(h) && w >= 0.01 && h >= 0.01 && w <= 1.e6 && h <= 1.e6;
}
size_t Tile::bytes() const {
    if (width < 1 || height < 1 || width > 100'000'000 || height > 100'000'000 || clip.w < 1 || clip.h < 1 ||
        clip.x < 0 || clip.y < 0 || clip.x > width - clip.w || clip.y > height - clip.h)
        return 0;
    return size_t(clip.w) * size_t(clip.h) * sizeof(uint32_t);
}
bool Budget::take(size_t bytes) {
    auto amount = used.load();
    do {
        if (bytes > limit - amount)
            return false;
    } while (!used.compare_exchange_weak(amount, amount + bytes));
    size_t high = peak.load();
    while (high < amount + bytes && !peak.compare_exchange_weak(high, amount + bytes)) {
    }
    return true;
}
bool Reservation::acquire(Budget& from, size_t size) {
    reset();
    if (!from.take(size))
        return false;
    pool = &from;
    amount = size;
    return true;
}
void Reservation::reset() {
    if (pool)
        pool->give(amount);
    pool = nullptr;
    amount = 0;
}
std::unique_ptr<Raster> Raster::make(Tile tile) {
    auto data = std::make_unique<Raster>();
    size_t bytes = tile.bytes();
    if (!bytes || !data->active.acquire(rasterFlight, bytes))
        return {};
    data->tile = tile;
    data->pixels.reset(new (std::nothrow) uint32_t[bytes / 4]);
    if (!data->pixels)
        return {};
    std::fill_n(data->pixels.get(), bytes / 4, 0xffffffffu);
    return data;
}
const Raster* Cache::get(const Tile& key) {
    for (auto it = items.begin(); it != items.end(); ++it) {
        if ((*it)->tile == key) {
            items.splice(items.begin(), items, it);
            return items.front().get();
        }
    }
    return nullptr;
}
bool Cache::put(std::unique_ptr<Raster> item) {
    if (!item || item->tile.bytes() > limit)
        return false;
    if (get(item->tile))
        return true;
    while (bytes > limit - item->tile.bytes()) {
        bytes -= items.back()->tile.bytes();
        items.pop_back();
    }
    items.push_front(std::move(item));
    bytes += items.front()->tile.bytes();
    items.front()->active.reset(); // Transfer, with no presentation copy.
    return true;
}
Point rotate(Point p, int turns) {
    switch (turns & 3) {
    case 1:
        return {1 - p.y, p.x};
    case 2:
        return {1 - p.x, 1 - p.y};
    case 3:
        return {p.y, 1 - p.x};
    default:
        return p;
    }
}
Box rotate(Box r, int turns) {
    auto a = rotate(Point{r.left, r.top}, turns), b = rotate(Point{r.right, r.bottom}, turns);
    return {float(std::min(a.x, b.x)), float(std::min(a.y, b.y)), float(std::max(a.x, b.x)),
            float(std::max(a.y, b.y))};
}
Point PageFrame::device(Point uv, int rotation) const {
    auto r = rotate(uv, rotation);
    return {left + r.x * width, top + r.y * height};
}
Point PageFrame::unscaled(Point at, int rotation) const {
    return rotate(Point{(at.x - left) / width, (at.y - top) / height}, -rotation);
}
bool PageFrame::contains(Point p) const {
    return p.x >= left && p.x < left + width && p.y >= top && p.y < top + height;
}
void Layout::reset(int n, int initial, Size points) {
    if (n < 0 || n > maxPages || !points.valid())
        throw std::invalid_argument("Page geometry");
    sizes.assign(n, Geometry{points});
    rows.resize(n);
    page = std::clamp(initial, 0, std::max(0, n - 1));
    x = y = 0;
    if (n)
        setSize(page, points);
    reflow();
    if (n)
        jump(page);
}
void Layout::setSize(int index, Size points, bool failed) {
    if (index < 0 || index >= count())
        return;
    if (points.valid())
        sizes[index].points = points;
    sizes[index].known = true;
    sizes[index].failed = failed || !points.valid();
}
void Layout::reflow() {
    width = std::max(1, width);
    height = std::max(1, height);
    const double scale = opts.dpi / 72.;
    const int margin = std::max(4, int(std::round(opts.dpi * 16. / 96)));
    double top = margin;
    totalW = width;
    for (int i = 0; i < count(); ++i) {
        Size s = sizes[i].points.turned(opts.rotation);
        double zoom = std::clamp(opts.zoom, 0.25, 8.);
        if (opts.fit != Fit::Manual) {
            zoom = std::max(1, width - 2 * margin) / (s.w * scale);
            if (opts.fit == Fit::Page)
                zoom = std::min(zoom, std::max(1, height - 2 * margin) / (s.h * scale));
            zoom = std::min(zoom, 8.);
        }
        auto pixels = [&](double n) {
            return int(std::clamp(std::round(n * scale * zoom), 1., 100'000'000.));
        };
        int w = pixels(s.w), h = pixels(s.h);
        rows[i] = {opts.continuous ? top : std::max(double(margin), std::floor((height - h) * .5)), w, h,
                   zoom};
        if (opts.continuous || i == page) {
            totalW = std::max(totalW, double(w + 2 * margin));
            top += h + margin;
        }
    }
    totalH = std::max(double(height), top);
    if (count() && opts.continuous && top < height) {
        for (auto& r : rows)
            r.top += std::floor((height - top) * .5);
    }
    x = std::clamp(x, 0., maxX());
    y = std::clamp(y, 0., maxY());
}
void Layout::scroll(double sx, double sy) {
    x = std::clamp(std::round(sx), 0., maxX());
    y = std::clamp(std::round(sy), 0., maxY());
    if (count() && opts.continuous)
        page = atY(height * .5);
}
int Layout::atY(double py) const {
    if (!count())
        return -1;
    if (!opts.continuous)
        return page;
    auto end =
        std::upper_bound(rows.begin(), rows.end(), py + y, [](double a, const Row& b) { return a < b.top; });
    int i = std::max(0, int(end - rows.begin()) - 1);
    if (i + 1 < count() && py + y > (rows[i].top + rows[i].height + rows[i + 1].top) * .5)
        ++i;
    return i;
}
int Layout::hit(Point p) const {
    int i = atY(p.y);
    return i >= 0 && frame(i).contains(p) ? i : -1;
}
PageFrame Layout::frame(int i) const {
    const auto& r = rows.at(i);
    return {std::floor((totalW - r.width) * .5) - x, r.top - y, r.width, r.height, r.zoom};
}
Position Layout::anchor(Point at) const {
    if (!count())
        return {};
    int i = atY(at.y);
    return {i, frame(i).unscaled(at, opts.rotation)};
}
void Layout::restore(Position pos, Point at) {
    if (!count())
        return;
    pos.page = std::clamp(pos.page, 0, count() - 1);
    if (!opts.continuous && page != pos.page) {
        page = pos.page;
        reflow();
    }
    auto p = frame(pos.page).device(pos.uv, opts.rotation);
    scroll(x + p.x - at.x, y + p.y - at.y);
}
void Layout::jump(int i) {
    if (!count())
        return;
    page = std::clamp(i, 0, count() - 1);
    if (!opts.continuous)
        reflow();
    const auto& row = rows[page];
    int margin = std::max(4, int(std::round(opts.dpi * 16. / 96)));
    double sx = std::max(0., (totalW - std::max(width, row.width + 2 * margin)) * .5);
    scroll(sx, opts.continuous ? row.top - std::max(double(margin), (height - row.height) * .5) : 0.);
    page = std::clamp(i, 0, count() - 1);
}
std::pair<int, int> Layout::visible() const {
    if (!count())
        return {0, -1};
    return {atY(0), atY(height - 1.)};
}
std::vector<Tile> Layout::tiles(Id doc, int i, int edge) const {
    auto f = frame(i);
    std::vector<Tile> out;
    if (f.left >= width || f.top >= height || f.top + f.height <= 0 || f.left + f.width <= 0)
        return out;
    int l = std::max(0, int(-f.left)), t = std::max(0, int(-f.top));
    int right = std::min(f.width, int(width - f.left)), bottom = std::min(f.height, int(height - f.top));
    for (int y0 = t / edge * edge; y0 < bottom; y0 += edge) {
        for (int x0 = l / edge * edge; x0 < right; x0 += edge) {
            out.push_back({doc,
                           i,
                           f.width,
                           f.height,
                           opts.rotation,
                           {x0, y0, std::min(edge, f.width - x0), std::min(edge, f.height - y0)}});
        }
    }
    return out;
}
void History::add(std::deque<Position>& list, Position p) {
    if (list.size() == 50)
        list.pop_front();
    list.push_back(p);
}
std::optional<Position> History::move(Position current, bool forward) {
    auto& from = forward ? next : previous;
    if (from.empty())
        return {};
    auto p = from.back();
    from.pop_back();
    add(forward ? previous : next, current);
    return p;
}
static std::wstring_view trim(std::wstring_view s) {
    while (!s.empty() && std::iswspace(s.front()))
        s.remove_prefix(1);
    while (!s.empty() && std::iswspace(s.back()))
        s.remove_suffix(1);
    return s;
}
std::optional<int> pageNumber(std::wstring_view value, int pages) {
    auto s = trim(value);
    int n = 0;
    for (auto c : s) {
        if (c < L'0' || c > L'9' || n > (INT_MAX - (c - L'0')) / 10)
            return {};
        n = n * 10 + c - L'0';
    }
    if (n <= 0 || n > pages)
        return {};
    return n;
}
std::optional<double> zoomValue(std::wstring_view value) {
    auto s = trim(value);
    if (s.ends_with(L'%'))
        s = trim(s.substr(0, s.size() - 1));
    bool decimal = false;
    double n = 0, factor = 1;
    for (wchar_t c : s) {
        if (c == L'.' && !decimal) {
            decimal = true;
            continue;
        }
        if (c < L'0' || c > L'9')
            return {};
        if (decimal) {
            factor *= .1;
            n += factor * (c - L'0');
        } else
            n = n * 10 + (c - L'0');
    }
    if (n < 25 || n > 800)
        return {};
    return n / 100.;
}
std::optional<std::vector<Range>> normalizeRanges(std::vector<Range> ranges, int pages) {
    if (ranges.empty())
        return {};
    for (auto r : ranges)
        if (r.first < 1 || r.last < r.first || r.last > pages)
            return {};
    std::sort(ranges.begin(), ranges.end(), [](Range a, Range b) { return a.first < b.first; });
    std::vector<Range> out;
    for (auto r : ranges) {
        if (out.empty() || r.first - 1 > out.back().last)
            out.push_back(r);
        else
            out.back().last = std::max(out.back().last, r.last);
    }
    return out;
}
std::optional<std::vector<Range>> parseRanges(std::wstring_view value, int pages) {
    std::vector<Range> ranges;
    for (;;) {
        auto comma = value.find(L',');
        auto part = value.substr(0, comma);
        auto dash = part.find_first_of(L"-\u2013");
        auto first = pageNumber(part.substr(0, dash), pages);
        auto last = dash == part.npos ? first : pageNumber(part.substr(dash + 1), pages);
        if (!first || !last || ranges.size() == 128)
            return {};
        ranges.push_back({*first, *last});
        if (comma == value.npos)
            break;
        value.remove_prefix(comma + 1);
    }
    return normalizeRanges(std::move(ranges), pages);
}
bool validWebAddress(std::wstring_view value) {
    if (value.empty() || value.size() > 2048)
        return false;
#ifdef _WIN32
    if (!((value.size() >= 7 && !_wcsnicmp(value.data(), L"http://", 7)) ||
          (value.size() >= 8 && !_wcsnicmp(value.data(), L"https://", 8))))
        return false;
#else
    auto text = QString::fromWCharArray(value.data(), value.size());
    if (!text.startsWith("http://", Qt::CaseInsensitive) && !text.startsWith("https://", Qt::CaseInsensitive))
        return false;
#endif
    for (size_t i = 0; i < value.size(); ++i) {
        wchar_t c = value[i];
        if (c <= 32 || c == 127 || std::iswspace(c) ||
            wcschr(L"\\\"<>|^\x202a\x202b\x202c\x202d\x202e\x2066\x2067\x2068\x2069", c))
            return false;
        if (c == '%' && (i + 2 >= value.size() || !iswxdigit(value[i + 1]) || !iswxdigit(value[i + 2])))
            return false;
    }
#ifdef _WIN32
    URL_COMPONENTS parts{sizeof(parts)};
    parts.dwHostNameLength = parts.dwUserNameLength = parts.dwPasswordLength = DWORD(-1);
    if (!WinHttpCrackUrl(value.data(), DWORD(value.size()), 0, &parts) ||
        (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS) ||
        !parts.dwHostNameLength || parts.dwUserNameLength || parts.dwPasswordLength || !parts.nPort)
        return false;
#else
    QUrl url(text, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() || url.port(80) <= 0)
        return false;
#endif
    auto authority = value.substr(value.find(L"//") + 2);
    authority = authority.substr(0, authority.find_first_of(L"/?#"));
    return authority.find_first_of(L"@%") == authority.npos && !authority.ends_with(L':');
}
std::wstring nameOf(std::wstring_view path) {
#ifdef _WIN32
    return std::wstring(path.substr(path.find_last_of(L"\\/") + 1));
#else
    return std::wstring(path.substr(path.find_last_of(L'/') + 1));
#endif
}
} // namespace pdf
