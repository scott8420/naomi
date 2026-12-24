#include "core/Compare.hpp"

#include "core/Diff.hpp"
#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <optional>
#include <string_view>
#include <utility>

namespace naomi::core {

namespace {

using Lines = std::vector<std::string_view>;

Lines lines_of(std::string_view s) {   // as changed_lines counts them
    Lines out;
    for (;;) {
        const auto nl = s.find('\n');
        out.push_back(s.substr(0, nl));
        if (nl == std::string_view::npos) return out;
        s.remove_prefix(nl + 1);
    }
}

// GTK starts a line at these too, and then the rows wouldn't be the lines. One
// character for one, so places in the line stay right.
void append_shown(std::string& out, std::string_view line) {
    for (std::size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '\r') out += "\u240d";
        else if (line.substr(i, 3) == "\u2029") { out += "\u2424"; i += 2; }
        else out += line[i];
    }
}

int characters(std::string_view s) {
    return static_cast<int>(std::count_if(s.begin(), s.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

std::string_view trimmed(std::string_view s) {
    const auto a = s.find_first_not_of(" \t\r");
    return a == std::string_view::npos ? std::string_view() : s.substr(a, s.find_last_not_of(" \t\r") - a + 1);
}

// 0 to 100: how much of the longer one both begin and end with.
int likeness(std::string_view a, std::string_view b) {
    a = trimmed(a);
    b = trimmed(b);
    const std::size_t least = std::min(a.size(), b.size()), most = std::max(a.size(), b.size());
    if (least == 0) return 0;
    std::size_t head = 0, tail = 0;
    while (head < least && a[head] == b[head]) ++head;
    while (tail < least - head && a[a.size() - 1 - tail] == b[b.size() - 1 - tail]) ++tail;
    return static_cast<int>((head + tail) * 100 / most);
}

constexpr std::size_t kMostPairs = 10000;    // more than that aren't tried against each other
constexpr std::size_t kMostMarked = 5000;    // a longer line gets no marks inside

// Which old line stands beside which new one, in a stretch with more of one than of
// the other: a line put in above an edited one must not push it out of its place.
std::vector<std::pair<std::size_t, std::size_t>> alike(const Lines& a, RowRange x, const Lines& b, RowRange y) {
    const auto n = static_cast<std::size_t>(x.rows), m = static_cast<std::size_t>(y.rows);
    std::vector<std::pair<std::size_t, std::size_t>> out;
    if (n == m || n == 0 || m == 0 || n > kMostPairs / m) return out;
    const auto from_a = static_cast<std::size_t>(x.row - 1), from_b = static_cast<std::size_t>(y.row - 1);
    std::vector<int> like(n * m), best((n + 1) * (m + 1), 0);
    const auto at = [m](std::size_t i, std::size_t j) { return i * (m + 1) + j; };
    for (std::size_t i = n; i-- > 0;)
        for (std::size_t j = m; j-- > 0;) {
            int& l = like[i * m + j];
            l = likeness(a[from_a + i].substr(0, kMostMarked), b[from_b + j].substr(0, kMostMarked));
            if (l < 50) l = 0;
            best[at(i, j)] = std::max({best[at(i + 1, j)], best[at(i, j + 1)], l ? l + best[at(i + 1, j + 1)] : 0});
        }
    for (std::size_t i = 0, j = 0; i < n && j < m;) {
        const int l = like[i * m + j];
        if (l && best[at(i, j)] == l + best[at(i + 1, j + 1)]) out.emplace_back(i++, j++);
        else if (best[at(i, j)] == best[at(i + 1, j)]) ++i;
        else ++j;
    }
    return out;
}

class Rows {
public:
    Rows(const Lines& a, const Lines& b) : m_a(a), m_b(b) {}

    int  count() const { return static_cast<int>(c.was.numbers.size()); }
    void both() {      // the next line of each, beside each other
        const auto x = m_a[m_i], y = m_b[m_j];
        const auto kind = x == y ? RowKind::Same : RowKind::Changed;
        put(c.was, x, static_cast<int>(++m_i), kind);
        put(c.now, y, static_cast<int>(++m_j), kind);
        if (kind == RowKind::Changed) mark(x, y);
    }
    void was_only() {
        put(c.was, m_a[m_i], static_cast<int>(m_i) + 1, RowKind::Only);
        put(c.now, {}, 0, RowKind::Gap);
        ++m_i;
    }
    void now_only() {
        put(c.was, {}, 0, RowKind::Gap);
        put(c.now, m_b[m_j], static_cast<int>(m_j) + 1, RowKind::Only);
        ++m_j;
    }
    void side_by_side(std::size_t n, std::size_t m) {   // as far as there are two
        for (std::size_t k = 0; k < std::max(n, m); ++k) {
            if (k < n && k < m) both();
            else if (k < n) was_only();
            else now_only();
        }
    }
    std::size_t old_at() const { return m_i; }
    std::size_t new_at() const { return m_j; }

    Comparison c;

private:
    static void put(CompareSide& side, std::string_view line, int number, RowKind kind) {
        if (!side.numbers.empty()) side.text += '\n';
        append_shown(side.text, line);
        side.numbers.push_back(number);
        side.kinds.push_back(kind);
    }
    void mark(std::string_view x, std::string_view y) {
        if (std::max(x.size(), y.size()) > kMostMarked) return;
        const std::string a(x), b(y);
        const auto edits = edits_between(a, b);
        std::size_t gone = 0, come = 0;
        for (const auto& e : edits) { gone += e.was.size(); come += e.now.size(); }
        // Little in common: the whole line is news, and a patchwork of it says less.
        if (gone * 3 > a.size() * 2 && come * 3 > b.size() * 2) return;
        std::ptrdiff_t shift = 0;
        for (const auto& e : edits) {
            const auto there = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(e.at) + shift);
            if (!e.was.empty()) c.was.marks.push_back({count(), characters(x.substr(0, e.at)), characters(e.was)});
            if (!e.now.empty()) c.now.marks.push_back({count(), characters(y.substr(0, there)), characters(e.now)});
            shift += static_cast<std::ptrdiff_t>(e.now.size()) - static_cast<std::ptrdiff_t>(e.was.size());
        }
    }

    const Lines& m_a;
    const Lines& m_b;
    std::size_t m_i = 0, m_j = 0;   // the next line of each
};

}  // namespace

Comparison compare(const std::string& was, const std::string& now, const std::function<bool()>& stop) {
    const Lines a = lines_of(was), b = lines_of(now);
    Rows r(a, b);
    for (const auto& change : changed_lines(was, now)) {
        if (stop && stop()) return {};
        while (r.new_at() + 1 < static_cast<std::size_t>(change.line)) r.both();
        const int first = r.count() + 1;
        const std::size_t end_a = r.old_at() + static_cast<std::size_t>(change.gone), end_b = r.new_at() + static_cast<std::size_t>(change.lines);
        const std::size_t from_a = r.old_at(), from_b = r.new_at();
        for (const auto& [i, j] : alike(a, {static_cast<int>(from_a) + 1, change.gone}, b, {change.line, change.lines})) {
            r.side_by_side(from_a + i - r.old_at(), from_b + j - r.new_at());
            r.both();
        }
        r.side_by_side(end_a - r.old_at(), end_b - r.new_at());
        r.c.changes.push_back({first, r.count() + 1 - first});
    }
    while (r.new_at() < b.size()) r.both();
    return std::move(r.c);
}

int line_now(const Comparison& c, int row) {
    const auto& n = c.now.numbers;
    for (auto i = static_cast<std::size_t>(std::max(row, 1) - 1); i < n.size(); ++i) if (n[i] > 0) return n[i];
    for (auto i = n.size(); i-- > 0;) if (n[i] > 0) return n[i];
    return 1;
}

int row_of_line(const Comparison& c, int line) {
    const auto it = std::find(c.now.numbers.begin(), c.now.numbers.end(), std::max(line, 1));
    return static_cast<int>(it - c.now.numbers.begin()) + (it == c.now.numbers.end() ? 0 : 1);
}

int next_change(const Comparison& c, int row, int by) {
    if (by > 0) {
        for (std::size_t i = 0; i < c.changes.size(); ++i) if (c.changes[i].row > row) return static_cast<int>(i);
        return -1;
    }
    for (std::size_t i = c.changes.size(); i-- > 0;) if (c.changes[i].row < row) return static_cast<int>(i);
    return -1;
}

int change_at(const Comparison& c, int row) {
    for (std::size_t i = 0; i < c.changes.size(); ++i)
        if (row >= c.changes[i].row && row < c.changes[i].row + c.changes[i].rows) return static_cast<int>(i);
    return -1;
}

std::string without_gaps(const CompareSide& side, const std::string& selected, int row) {
    std::string out;
    for (std::size_t at = 0; at < selected.size(); ++row) {
        const auto nl = selected.find('\n', at);
        const auto end = nl == std::string::npos ? selected.size() : nl + 1;
        const auto i = static_cast<std::size_t>(std::max(row, 1) - 1);
        if (i < side.kinds.size() && side.kinds[i] != RowKind::Gap) out.append(selected, at, end - at);
        at = end;
    }
    return out;
}

std::string format_change(const Format& was, const Format& now) {
    std::vector<std::string> said;
    if (was.eol != now.eol) said.push_back(std::string("Line endings were ") + eol_name(was.eol) + " and are " + eol_name(now.eol));
    const auto name = [](const Format& f) { return std::string(encoding_name(f.encoding)) + (f.bom ? " with a BOM" : ""); };
    if (name(was) != name(now)) said.push_back("The encoding was " + name(was) + " and is " + name(now));
    std::string out;
    for (const auto& s : said) out += (out.empty() ? "" : ". ") + s;
    return out;
}

bool json_name(const std::string& path) {
    std::string end = std::filesystem::path(path).extension().string();
    std::transform(end.begin(), end.end(), end.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return end == ".json" || end == ".geojson" || end == ".topojson" || end == ".webmanifest";
}

bool json_bytes(const std::string& bytes) { return nlohmann::json::accept(bytes); }

}  // namespace naomi::core
