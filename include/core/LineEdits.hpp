#pragma once
#include "core/Search.hpp"   // Edit

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/LineEdits -- what the keys that work on whole lines make of a text:
// comment, duplicate. Also what is typed in the "go to line" box.
//
// A selection touches a line if any of it is in it; one that ends at the very
// start of a line has not touched that one.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

// Where the caret is, and the other end of the selection (the same place if
// nothing is selected). In bytes.
struct Caret {
    std::size_t at = 0, other = 0;
    bool operator==(const Caret&) const = default;
};

struct LineEdit {
    std::vector<Edit> edits;   // none: `why` says what stood in the way
    Caret             caret;   // afterwards
    std::string       why;
};

// How a language writes a comment: to the end of the line, around a piece of
// text, or both. Empty is "it doesn't".
struct CommentMarks {
    std::string line, open, close;
    bool operator==(const CommentMarks&) const = default;
};

// Comments the lines, or, if every one of them already is, takes that off. Blank
// lines don't count. The marks go in line, at the indentation the lines share.
// A language with only the "around" kind (HTML, CSS) gets one comment around them all.
LineEdit toggle_comment(const std::string& text, const Caret& caret, const CommentMarks& marks);

// The lines again, right below. `down`: the caret goes to the lower ones.
LineEdit duplicate_lines(const std::string& text, const Caret& caret, bool down);

// "120" or "120:7": line and column, from 1. Nothing if it is neither.
std::optional<std::pair<int, int>> parse_place(const std::string& typed);

}  // namespace naomi::core
