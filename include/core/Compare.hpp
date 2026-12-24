#pragma once
#include "core/TextFile.hpp"

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Compare -- two texts side by side, row by row. Both sides have the same
// rows: where one has no line for the other's, it has a gap. Which lines changed
// is core/Diff's; here is how they stand beside each other.
//
// Also which files are Plunk's to compare: it reads JSON, and nothing else.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

enum class RowKind { Same, Changed, Only, Gap };   // Only: the other side has a gap there

struct RowMark {                 // the part of a changed line that differs, in characters
    int row = 1, from = 0, length = 0;
    bool operator==(const RowMark&) const = default;
};

struct CompareSide {
    // What to show, one line for a row. Carriage returns and other line ends inside
    // a line are shown as signs.
    std::string          text;
    std::vector<int>     numbers;   // of the file's lines, from 1; 0 = a gap
    std::vector<RowKind> kinds;
    std::vector<RowMark> marks;     // in order
    bool operator==(const CompareSide&) const = default;
};

struct RowRange {
    int row = 1, rows = 0;          // rows count from 1
    bool operator==(const RowRange&) const = default;
};

struct Comparison {
    CompareSide was, now;
    std::vector<RowRange> changes;  // in order
    bool operator==(const Comparison&) const = default;
};

// May take a moment on a big text. Cut short by `stop`, it is of no use.
Comparison compare(const std::string& was, const std::string& now, const std::function<bool()>& stop = {});

// The line of the new text that a row is about: its own, or the next one there is.
int line_now(const Comparison& c, int row);
int row_of_line(const Comparison& c, int line);     // the other way; the last row if there is no such line

// The change to go to from `row`, forwards (1) or back (-1); -1 = there is none.
int next_change(const Comparison& c, int row, int by);
int change_at(const Comparison& c, int row);        // the one `row` is in, or -1

// What was selected, from `row` on, without the gaps.
std::string without_gaps(const CompareSide& side, const std::string& selected, int row);

// What differs that the text doesn't show: "Line endings were CRLF and are LF". "" = nothing.
std::string format_change(const Format& was, const Format& now);

bool json_name(const std::string& path);            // by its ending
bool json_bytes(const std::string& bytes);          // and is it, really

}  // namespace naomi::core
