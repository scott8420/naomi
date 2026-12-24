#include "core/Compare.hpp"
#include "core/Diff.hpp"
#include "selftest.hpp"

#include <random>
#include <string>
#include <vector>

// Two texts side by side: the same rows on both sides, nothing lost and nothing
// made up, whatever the texts are. And which files go to Plunk.

namespace core = naomi::core;
using core::RowKind;

namespace {

// "1=1 2~2 3- +3": the same, changed, only the old one's, only the new one's.
std::string told(const core::Comparison& c) {
    std::string s;
    for (std::size_t i = 0; i < c.was.numbers.size(); ++i) {
        const int a = c.was.numbers[i], b = c.now.numbers[i];
        if (!s.empty()) s += ' ';
        if (a) s += std::to_string(a);
        s += !b ? "-" : !a ? "+" : c.was.kinds[i] == RowKind::Same ? "=" : "~";
        if (b) s += std::to_string(b);
    }
    return s;
}

std::string marks(const core::CompareSide& side) {
    std::string s;
    for (const auto& m : side.marks) s += std::to_string(m.row) + ":" + std::to_string(m.from) + "+" + std::to_string(m.length) + " ";
    return s;
}

void test_rows() {
    const auto is = [](const std::string& name, const std::string& was, const std::string& now, const std::string& want) {
        const auto got = told(core::compare(was, now));
        check("compare: " + name, got == want, got);
    };
    is("the same", "a\nb\n", "a\nb\n", "1=1 2=2 3=3");
    is("both empty", "", "", "1=1");
    is("one line changed", "a\nb\nc\n", "a\nB\nc\n", "1=1 2~2 3=3 4=4");
    is("lines put in", "a\nc\n", "a\nb\nb\nc\n", "1=1 +2 +3 2=4 3=5");
    is("lines taken out", "a\nb\nb\nc\n", "a\nc\n", "1=1 2- 3- 4=2 5=3");
    is("at the top and the bottom", "b\nc", "a\nb", "+1 1=2 2-");
    is("from nothing", "", "a\nb", "1~1 +2");
    is("a line above an edited one", "one\nint width = 10;\ntwo", "one\nfloat other;\nint width = 20;\ntwo", "1=1 +2 2~3 3=4");
    is("an edited one above a line", "one\nint width = 10;\ntwo", "one\nint width = 20;\nfloat other;\ntwo", "1=1 2~2 +3 3=4");
    is("one of three stays", "x\nfirst thing;\nsecond thing here;\nlast;\ny", "x\nsecond thing there;\ny", "1=1 2- 3~2 4- 5=3");
    is("the last newline gone", "a\n", "a", "1=1 2-");

    auto c = core::compare("a\n", "a");
    check("compare: a line for each row", c.was.text == "a\n" && c.now.text == "a\n" && c.now.numbers == std::vector<int>{1, 0});
    c = core::compare("int a = 1; // é x\n", "int a = 12; // é yy\n");
    check("compare: what differs in a line, in characters", marks(c.now) == "1:9+1 1:17+2 " && marks(c.was) == "1:16+1 ", marks(c.was) + "| " + marks(c.now));
    c = core::compare("if (ready)\n", "return nothing;\n");
    check("compare: nothing in common, nothing marked", c.was.marks.empty() && c.now.marks.empty() && c.was.kinds[0] == RowKind::Changed);
    c = core::compare("a \nb\n", "a\nb\n");
    check("compare: a space at the end", marks(c.was) == "1:1+1 " && c.now.marks.empty(), marks(c.was));
    c = core::compare("a\r\nb\u2029c\n", "a\nb\u2029c\n");
    check("compare: line ends GTK would add are signs", c.was.text == "a\u240d\nb\u2424c\n" && marks(c.was) == "1:1+1 ", c.was.text);
}

void test_places() {
    const auto c = core::compare("a\nb\nc\nd\ne", "a\nc\nd\nx\ny\ne\nz");   // 1=1 2- 3=2 4=3 +4 +5 5=6 +7
    check("compare: its changes", c.changes == std::vector<core::RowRange>{{2, 1}, {5, 2}, {8, 1}}, told(c));
    check("compare: next and previous", core::next_change(c, 1, 1) == 0 && core::next_change(c, 2, 1) == 1 && core::next_change(c, 8, 1) == -1 &&
          core::next_change(c, 6, -1) == 1 && core::next_change(c, 5, -1) == 0 && core::next_change(c, 2, -1) == -1);
    check("compare: which one a row is in", core::change_at(c, 6) == 1 && core::change_at(c, 7) == -1 && core::change_at(c, 2) == 0);
    check("compare: a row's line", core::line_now(c, 2) == 2 && core::line_now(c, 6) == 5 && core::line_now(c, 99) == 7 && core::line_now(c, 0) == 1);
    check("compare: a line's row", core::row_of_line(c, 1) == 1 && core::row_of_line(c, 4) == 5 && core::row_of_line(c, 99) == 8);
    check("compare: copying leaves the gaps out", core::without_gaps(c.now, "\nc\nd\n", 2) == "c\nd\n" &&
          core::without_gaps(c.was, "b\nc\nd\n\n\ne", 2) == "b\nc\nd\ne" && core::without_gaps(c.was, "", 1).empty());
    check("compare: a line ending before a gap is kept", core::without_gaps(c.was, "d\n", 4) == "d\n");
}

// Whatever the texts: each side without its gaps is its text again.
void test_any() {
    std::mt19937 dice(14);
    const std::vector<std::string> bits = {"alpha", "beta", "", "  if (x)", "}", "gamma = 1;", "gamma = 2;", "é ü", "x\r", "\u2029"};
    const auto text = [&](int most) {
        std::string s;
        for (int n = static_cast<int>(dice() % static_cast<unsigned>(most)); n > 0; --n) s += bits[dice() % bits.size()] + (dice() % 9 ? "\n" : "");
        return s;
    };
    const auto shown = [](std::string s) {
        for (const auto& [from, to] : {std::pair<std::string, std::string>{"\r", "\u240d"}, {"\u2029", "\u2424"}})
            for (std::size_t at = 0; (at = s.find(from, at)) != std::string::npos; at += to.size()) s.replace(at, from.size(), to);
        return s;
    };
    std::string bad;
    for (int i = 0; i < 3000 && bad.empty(); ++i) {
        const std::string was = text(14), now = i % 3 ? text(14) : was + text(4);
        const auto c = core::compare(was, now);
        const auto rows = c.was.numbers.size();
        bool ok = rows == c.now.numbers.size() && rows == c.was.kinds.size() && rows == c.now.kinds.size();
        for (const auto& [side, whole] : {std::pair(&c.was, shown(was)), {&c.now, shown(now)}}) {
            std::string back = core::without_gaps(*side, side->text, 1);
            if (back.size() == whole.size() + 1 && back.ends_with('\n')) back.pop_back();   // the text ends where a gap begins
            ok = ok && back == whole;
            int last = 0;
            for (const int n : side->numbers) if (n) ok = ok && n == ++last;
        }
        std::vector<bool> in(rows, false);
        for (const auto& r : c.changes) for (int k = 0; k < r.rows; ++k) in[static_cast<std::size_t>(r.row - 1 + k)] = true;
        for (std::size_t k = 0; k < rows; ++k) {
            ok = ok && (in[k] || c.was.kinds[k] == RowKind::Same) && !(c.was.numbers[k] == 0 && c.now.numbers[k] == 0);
            ok = ok && (c.was.kinds[k] == RowKind::Gap) == (c.now.kinds[k] == RowKind::Only) && (c.was.kinds[k] == RowKind::Changed) == (c.now.kinds[k] == RowKind::Changed);
        }
        if (!ok) bad = "[" + was + "] [" + now + "] " + told(c);
    }
    check("compare: 3000 made-up pairs lose nothing", bad.empty(), bad);

    std::string was, now;
    for (int i = 0; i < 60000; ++i) {
        was += "line " + std::to_string(i) + " of the old\n";
        now += "row " + std::to_string(i * 7) + " of another\n";
    }
    const auto c = core::compare(was, now);
    check("compare: two big texts with nothing in common", c.changes.size() == 1 && c.was.numbers.size() == 60001);
}

void test_whose() {
    core::Format lf, crlf, bom;
    crlf.eol = core::Eol::CrLf;
    bom.bom = true;
    check("compare: line endings and encoding", core::format_change(lf, lf).empty() && core::format_change(crlf, lf) == "Line endings were CRLF and are LF" &&
          core::format_change(lf, bom) == "The encoding was UTF-8 and is UTF-8 with a BOM", core::format_change(crlf, bom));
    check("compare: named like JSON", core::json_name("/a/b.json") && core::json_name("X.JSON") && core::json_name("map.geojson") &&
          !core::json_name("a.jsonl") && !core::json_name("json") && !core::json_name("a.cpp") && !core::json_name(""));
    check("compare: is JSON", core::json_bytes("{\"a\": [1, null]}\n") && core::json_bytes("\xEF\xBB\xBF[]"));
    check("compare: isn't", !core::json_bytes("") && !core::json_bytes("{\"a\": 1,}") && !core::json_bytes("// x\n{}") && !core::json_bytes("# Naomi"));
}

}  // namespace

void test_compare() {
    test_rows();
    test_places();
    test_any();
    test_whose();
}
