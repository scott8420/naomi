#include "core/Diff.hpp"

#include <algorithm>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace naomi::core {

namespace {

bool blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
bool inside_character(const std::string& s, std::size_t at) {
    return at < s.size() && (static_cast<unsigned char>(s[at]) & 0xC0) == 0x80;
}

struct Range {
    std::size_t begin, end;
    std::size_t size() const { return end - begin; }
};

using Ids   = std::vector<int>;
using Pairs = std::vector<std::pair<std::size_t, std::size_t>>;

// Myers' shortest edit script, as the pairs that stay. Nothing if it would take
// more than `most` changes.
std::optional<Pairs> common(const Ids& a, const Ids& b, int most) {
    const int n = static_cast<int>(a.size()), m = static_cast<int>(b.size());
    const auto same = [&](int x, int y) { return a[static_cast<std::size_t>(x)] == b[static_cast<std::size_t>(y)]; };
    most = std::min(most, n + m);
    std::vector<int> v(static_cast<std::size_t>(2 * most + 3), 0);
    const auto at = [&](std::vector<int>& w, int k) -> int& { return w[static_cast<std::size_t>(k + most + 1)]; };
    std::vector<std::vector<int>> trail;   // trail[d]: v[-d..d] once d changes are made
    for (int d = 0; d <= most; ++d) {
        bool there = false;
        for (int k = -d; k <= d && !there; k += 2) {
            int x = k == -d || (k != d && at(v, k - 1) < at(v, k + 1)) ? at(v, k + 1) : at(v, k - 1) + 1;
            while (x < n && x - k < m && x - k >= 0 && same(x, x - k)) ++x;
            at(v, k) = x;
            there = x >= n && x - k >= m;
        }
        trail.emplace_back(v.begin() + (most + 1 - d), v.begin() + (most + 1 + d + 1));
        if (!there) continue;
        Pairs out;
        int x = n, y = m;
        for (int e = d; e > 0; --e) {
            const auto& w = trail[static_cast<std::size_t>(e - 1)];
            const auto seen = [&](int k) { return k < -(e - 1) || k > e - 1 ? -1 : w[static_cast<std::size_t>(k + e - 1)]; };
            const int k = x - y;
            const int from = k == -e || (k != e && seen(k - 1) < seen(k + 1)) ? k + 1 : k - 1;
            const int px = seen(from), py = px - from;
            const int sx = from == k + 1 ? px : px + 1;   // where the diagonal began
            while (x > sx) { --x; --y; out.emplace_back(x, y); }
            x = px;
            y = py;
        }
        while (x > 0) { --x; --y; out.emplace_back(x, y); }
        std::reverse(out.begin(), out.end());
        return out;
    }
    return std::nullopt;
}

class Differ {
public:
    Differ(const std::string& a, const std::string& b) : m_a(a), m_b(b) {}

    std::vector<Edit> all() {
        // Most formatting is spacing and nothing else, and then there is no
        // guessing which text went where.
        if (only_spacing({0, m_a.size()}, {0, m_b.size()})) { spacing({0, m_a.size()}, {0, m_b.size()}); return std::move(m_out); }
        // Lines, compared without their spacing: a file that is only indented
        // anew has every line in common.
        const auto a = lines(m_a), b = lines(m_b);
        const auto kept = common(ids(m_a, a, true), ids(m_b, b, true), 2000);
        if (!kept) region({0, m_a.size()}, {0, m_b.size()});
        else between(a, b, *kept, [this](Range x, Range y) { region(x, y); }, true);
        return std::move(m_out);
    }

private:
    static std::vector<Range> lines(const std::string& s) {
        std::vector<Range> out;
        for (std::size_t at = 0; at < s.size();) {
            const auto nl = s.find('\n', at);
            const auto end = nl == std::string::npos ? s.size() : nl + 1;
            out.push_back({at, end});
            at = end;
        }
        return out;
    }
    static std::vector<Range> tokens(const std::string& s, Range r) {
        const auto word = [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (static_cast<unsigned char>(c) & 0x80);
        };
        std::vector<Range> out;
        for (std::size_t at = r.begin; at < r.end;) {
            std::size_t end = at + 1;
            if (blank(s[at])) while (end < r.end && blank(s[end])) ++end;
            else if (word(s[at])) while (end < r.end && word(s[end])) ++end;
            out.push_back({at, end});
            at = end;
        }
        return out;
    }
    Ids ids(const std::string& s, const std::vector<Range>& parts, bool spaceless) {
        Ids out;
        for (const auto& p : parts) {
            std::string key = s.substr(p.begin, p.size());
            if (spaceless) std::erase_if(key, blank);
            out.push_back(m_ids.try_emplace(std::move(key), static_cast<int>(m_ids.size())).first->second);
        }
        return out;
    }

    // Calls f for each stretch between the pairs that stay, and for the kept ones too if asked.
    template <class F>
    void between(const std::vector<Range>& a, const std::vector<Range>& b, const Pairs& kept, F f, bool kept_too) {
        const auto span = [](const std::vector<Range>& v, std::size_t from, std::size_t to, std::size_t end) {
            const std::size_t at = from < v.size() ? v[from].begin : end;
            return Range{at, to > from ? v[to - 1].end : at};
        };
        const std::size_t a_end = a.empty() ? 0 : a.back().end, b_end = b.empty() ? 0 : b.back().end;
        std::size_t i = 0, j = 0;
        for (std::size_t p = 0; p <= kept.size();) {
            const auto [x, y] = p < kept.size() ? kept[p] : std::pair(a.size(), b.size());
            if (x > i || y > j) f(span(a, i, x, a_end), span(b, j, y, b_end));
            i = x;
            j = y;
            if (p == kept.size()) break;
            while (p < kept.size() && kept[p].first == i && kept[p].second == j) ++i, ++j, ++p;
            if (kept_too) f(span(a, x, i, a_end), span(b, y, j, b_end));
        }
    }

    void region(Range a, Range b) {
        if (std::string_view(m_a).substr(a.begin, a.size()) == std::string_view(m_b).substr(b.begin, b.size())) return;
        if (only_spacing(a, b)) { spacing(a, b); return; }
        const auto x = tokens(m_a, a), y = tokens(m_b, b);
        const auto kept = x.empty() || y.empty() ? std::nullopt : common(ids(m_a, x, false), ids(m_b, y, false), 400);
        if (!kept) change(a, b);
        else {
            // Empty stretches need a place: the token before knows it.
            std::size_t i = a.begin, j = b.begin;
            for (std::size_t p = 0; p <= kept->size(); ++p) {
                const bool last = p == kept->size();
                const Range to_a = last ? Range{a.end, a.end} : x[(*kept)[p].first];
                const Range to_b = last ? Range{b.end, b.end} : y[(*kept)[p].second];
                change({i, to_a.begin}, {j, to_b.begin});
                i = to_a.end;
                j = to_b.end;
            }
        }
    }

    bool only_spacing(Range a, Range b) const {
        for (;;) {
            while (a.begin < a.end && blank(m_a[a.begin])) ++a.begin;
            while (b.begin < b.end && blank(m_b[b.begin])) ++b.begin;
            if (a.begin == a.end || b.begin == b.end) return a.begin == a.end && b.begin == b.end;
            if (m_a[a.begin++] != m_b[b.begin++]) return false;
        }
    }

    void spacing(Range a, Range b) {
        for (;;) {
            Range x{a.begin, a.begin}, y{b.begin, b.begin};
            while (x.end < a.end && blank(m_a[x.end])) ++x.end;
            while (y.end < b.end && blank(m_b[y.end])) ++y.end;
            change(x, y);
            a.begin = x.end;
            b.begin = y.end;
            if (a.begin == a.end) return;
            ++a.begin;
            ++b.begin;
        }
    }

    // What the two have in common at either end is left out.
    void change(Range a, Range b) {
        while (a.size() && b.size() && m_a[a.begin] == m_b[b.begin]) ++a.begin, ++b.begin;
        while (inside_character(m_a, a.begin) || inside_character(m_b, b.begin)) --a.begin, --b.begin;
        while (a.size() && b.size() && m_a[a.end - 1] == m_b[b.end - 1]) --a.end, --b.end;
        while (inside_character(m_a, a.end) || inside_character(m_b, b.end)) ++a.end, ++b.end;
        if (!a.size() && !b.size()) return;
        if (!m_out.empty() && m_out.back().at + m_out.back().was.size() == a.begin) {
            m_out.back().was += m_a.substr(a.begin, a.size());
            m_out.back().now += m_b.substr(b.begin, b.size());
        } else m_out.push_back({a.begin, m_a.substr(a.begin, a.size()), m_b.substr(b.begin, b.size())});
    }

    const std::string& m_a;
    const std::string& m_b;
    std::unordered_map<std::string, int> m_ids;
    std::vector<Edit> m_out;

    friend std::vector<Edit> naomi::core::edits_between(const std::string&, const std::string&);
};

}  // namespace

std::vector<Edit> edits_between(const std::string& was, const std::string& now) {
    auto out = Differ(was, now).all();
    std::string check;
    if (apply_edits(was, out, check) && check == now) return out;
    Differ whole(was, now);   // never seen, and never to be: the text matters more than the caret
    whole.change({0, was.size()}, {0, now.size()});
    return whole.m_out;
}

std::vector<LineChange> changed_lines(const std::string& was, const std::string& now) {
    const auto split = [](std::string_view s) {
        std::vector<std::string_view> out;
        for (;;) {
            const auto nl = s.find('\n');
            out.push_back(s.substr(0, nl));
            if (nl == std::string_view::npos) return out;
            s.remove_prefix(nl + 1);
        }
    };
    const auto a = split(was), b = split(now);
    std::size_t head = 0, tail = 0;   // most typing is in one place
    while (head < a.size() && head < b.size() && a[head] == b[head]) ++head;
    while (tail < a.size() - head && tail < b.size() - head && a[a.size() - 1 - tail] == b[b.size() - 1 - tail]) ++tail;

    std::unordered_map<std::string_view, int> known;
    const auto ids = [&](const std::vector<std::string_view>& v) {
        Ids out;
        for (std::size_t i = head; i < v.size() - tail; ++i) out.push_back(known.try_emplace(v[i], static_cast<int>(known.size())).first->second);
        return out;
    };
    const Ids x = ids(a), y = ids(b);
    auto kept = common(x, y, 2000).value_or(Pairs{});
    kept.emplace_back(x.size(), y.size());
    std::vector<LineChange> out;
    std::size_t i = 0, j = 0;
    for (const auto& [p, q] : kept) {
        if (p > i || q > j) out.push_back({static_cast<int>(head + j) + 1, static_cast<int>(q - j), static_cast<int>(p - i)});
        i = p + 1;
        j = q + 1;
    }
    return out;
}

std::vector<Edit> one_edit(const std::string& was, const std::vector<Edit>& edits) {
    if (edits.size() < 2) return edits;
    Edit all{edits.front().at, "", ""};
    std::size_t at = all.at;
    for (const auto& e : edits) {
        all.now.append(was, at, e.at - at);
        all.now += e.now;
        at = e.at + e.was.size();
    }
    all.was = was.substr(all.at, at - all.at);
    return {all};
}

std::size_t place_after(const std::string& was, const std::vector<Edit>& edits, std::size_t at) {
    at = std::min(at, was.size());
    const bool behind = at > 0 && !blank(was[at - 1]);
    std::size_t gone = 0, come = 0;   // before the caret, so far
    for (const auto& e : edits) {
        const std::size_t end = e.at + e.was.size();
        if (e.at > at) break;
        if (end < at) {
            gone += e.was.size();
            come += e.now.size();
            continue;
        }
        const std::size_t start = e.at - gone + come;
        if (behind && at == e.at) return start;
        const bool spaces_left = std::all_of(was.begin() + static_cast<std::ptrdiff_t>(at), was.begin() + static_cast<std::ptrdiff_t>(end), blank);
        if (!behind && spaces_left) return start + e.now.size();
        std::size_t in = std::min(at - e.at, e.now.size());
        while (inside_character(e.now, in)) --in;
        return start + in;
    }
    return at - gone + come;
}

}  // namespace naomi::core
