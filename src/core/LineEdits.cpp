#include "core/LineEdits.hpp"

#include "core/Diff.hpp"

#include <algorithm>
#include <cctype>
#include <string_view>

namespace naomi::core {

namespace {

struct Line { std::size_t begin, end, next; };   // end: before its line ending; next: after it

bool ends_line(char c) { return c == '\n' || c == '\r'; }

Line line_from(const std::string& s, std::size_t begin) {
    std::size_t end = begin;
    while (end < s.size() && !ends_line(s[end])) ++end;
    std::size_t next = end;
    if (next < s.size()) next += s[next] == '\r' && next + 1 < s.size() && s[next + 1] == '\n' ? 2 : 1;
    return {begin, end, next};
}

std::vector<Line> touched(const std::string& s, const Caret& c) {
    const std::size_t from = std::min({c.at, c.other, s.size()}), to = std::min(std::max(c.at, c.other), s.size());
    std::size_t begin = from;
    if (begin > 0 && begin < s.size() && s[begin] == '\n' && s[begin - 1] == '\r') --begin;   // between the two
    while (begin > 0 && !ends_line(s[begin - 1])) --begin;
    std::vector<Line> out{line_from(s, begin)};
    while (out.back().next < to && out.back().next > out.back().end) out.push_back(line_from(s, out.back().next));
    return out;
}

bool blank(char c) { return c == ' ' || c == '\t'; }

std::size_t first_word(const std::string& s, const Line& l) {
    std::size_t i = l.begin;
    while (i < l.end && blank(s[i])) ++i;
    return i;
}

bool same_letters(std::string_view a, std::string_view b) {   // batch files write REM as they like
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

// Is the line comment's mark here? One made of letters must be a whole word.
bool marked(const std::string& s, std::size_t at, std::size_t end, const std::string& mark) {
    if (at + mark.size() > end || !same_letters(std::string_view(s).substr(at, mark.size()), mark)) return false;
    const auto letter = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    return !letter(mark.back()) || at + mark.size() == end || !letter(s[at + mark.size()]);
}

Caret place(const std::string& was, const std::vector<Edit>& edits, const Caret& c) {
    Caret out{place_after(was, edits, c.at), place_after(was, edits, c.other)};
    if (c.at == c.other) return out;
    // A selection from the start of a line still starts there.
    const std::size_t from = std::min(c.at, c.other);
    if (from == 0 || ends_line(was[from - 1])) (c.at < c.other ? out.at : out.other) = from;
    return out;
}

LineEdit by_line(const std::string& s, const Caret& caret, const std::vector<Line>& lines, const std::string& mark) {
    std::vector<Line> full;
    for (const auto& l : lines) if (first_word(s, l) < l.end) full.push_back(l);
    LineEdit r;
    if (full.empty()) {   // nothing but blanks: a comment to write in
        r.edits.push_back({lines.front().end, "", mark + " "});
    } else if (std::all_of(full.begin(), full.end(), [&](const Line& l) { return marked(s, first_word(s, l), l.end, mark); })) {
        for (const auto& l : full) {
            const std::size_t at = first_word(s, l), past = at + mark.size();
            const std::size_t space = past < l.end && s[past] == ' ' ? 1 : 0;
            r.edits.push_back({at, s.substr(at, mark.size() + space), ""});
        }
    } else {
        std::string shared = s.substr(full.front().begin, first_word(s, full.front()) - full.front().begin);
        for (const auto& l : full) {
            std::size_t n = 0;
            while (n < shared.size() && l.begin + n < l.end && s[l.begin + n] == shared[n]) ++n;
            shared.resize(n);
        }
        for (const auto& l : full) r.edits.push_back({l.begin + shared.size(), "", mark + " "});
    }
    r.caret = place(s, r.edits, caret);
    return r;
}

LineEdit around(const std::string& s, const Caret& caret, const std::vector<Line>& lines, const CommentMarks& m) {
    std::size_t from = lines.front().begin, to = lines.back().end;
    const auto space = [&](char c) { return blank(c) || ends_line(c); };
    while (from < to && space(s[from])) ++from;
    while (to > from && space(s[to - 1])) --to;
    LineEdit r;
    if (from == to) {   // nothing but blanks: a comment to write in
        const std::size_t at = lines.front().end;
        r.edits.push_back({at, "", m.open + " " + " " + m.close});
        r.caret = {at + m.open.size() + 1, at + m.open.size() + 1};
        return r;
    }
    const std::string all = s.substr(from, to - from);
    const bool is = all.size() >= m.open.size() + m.close.size() && all.starts_with(m.open) && all.ends_with(m.close);
    std::string inside = is ? all.substr(m.open.size(), all.size() - m.open.size() - m.close.size()) : all;
    if (inside.find(m.close) != std::string::npos || inside.find(m.open) != std::string::npos) {
        r.caret = caret;
        r.why = "There is a comment inside those lines already, and one can't go in another";
        return r;
    }
    if (is) {
        const std::size_t a = inside.starts_with(' ') ? 1 : 0, b = inside.size() > a && inside.ends_with(' ') ? 1 : 0;
        const std::size_t open = m.open.size() + a, close = m.close.size() + b;
        r.edits.push_back({from, all.substr(0, open), ""});
        r.edits.push_back({to - close, all.substr(all.size() - close), ""});
    } else {
        r.edits.push_back({from, "", m.open + " "});
        r.edits.push_back({to, "", " " + m.close});
    }
    r.caret = place(s, r.edits, caret);
    if (!is && caret.at != caret.other && std::max(caret.at, caret.other) == to)   // the far mark is selected too
        (caret.at > caret.other ? r.caret.at : r.caret.other) += r.edits.back().now.size();
    return r;
}

}  // namespace

LineEdit toggle_comment(const std::string& text, const Caret& caret, const CommentMarks& marks) {
    const auto lines = touched(text, caret);
    if (!marks.line.empty()) return by_line(text, caret, lines, marks.line);
    if (!marks.open.empty() && !marks.close.empty()) return around(text, caret, lines, marks);
    return {{}, caret, "This language has no comments"};
}

LineEdit duplicate_lines(const std::string& text, const Caret& caret, bool down) {
    const auto lines = touched(text, caret);
    const std::size_t begin = lines.front().begin, next = lines.back().next;
    const bool last = next == lines.back().end;   // no line ending to copy: the file's own kind, from the line above
    std::string ending;
    if (last) {
        std::size_t e = begin;
        while (e > 0 && ends_line(text[e - 1]) && begin - e < 2) --e;
        ending = text.substr(e, begin - e);
        if (ending != "\r\n" && ending.size() == 2) ending.erase(0, 1);   // two of them: a blank line above
        if (ending.empty()) ending = "\n";
    }
    LineEdit r;
    r.edits.push_back({next, "", ending + text.substr(begin, next - begin)});
    const std::size_t by = down ? r.edits.front().now.size() : 0;
    r.caret = {std::min(caret.at, text.size()) + by, std::min(caret.other, text.size()) + by};
    return r;
}

std::optional<std::pair<int, int>> parse_place(const std::string& typed) {
    std::pair<int, int> out{0, 0};
    std::size_t i = 0;
    const auto spaces = [&] { while (i < typed.size() && blank(typed[i])) ++i; };
    const auto number = [&](int& n) {
        const std::size_t start = i;
        for (; i < typed.size() && typed[i] >= '0' && typed[i] <= '9'; ++i) n = std::min(n, 100'000'000) * 10 + (typed[i] - '0');
        return i > start;
    };
    spaces();
    if (!number(out.first)) return std::nullopt;
    spaces();
    if (i < typed.size() && (typed[i] == ':' || typed[i] == ',')) {
        ++i;
        spaces();
        number(out.second);   // "120:" on the way to "120:7"
        spaces();
    }
    if (i != typed.size()) return std::nullopt;
    return std::pair{std::max(out.first, 1), std::max(out.second, 1)};
}

}  // namespace naomi::core
