#pragma once
#include "core/Search.hpp"   // Edit

#include <cstddef>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Diff -- one text to another in small edits, so that what didn't change
// is never touched and the caret can stay by its text.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

// In order, not overlapping; apply_edits(was, them) is exactly `now`. Where only
// the spacing differs, only the spacing is edited. Never slow: texts with little
// in common get fewer, bigger edits.
std::vector<Edit> edits_between(const std::string& was, const std::string& now);

// The same change as a single edit, from the first of them to the last.
std::vector<Edit> one_edit(const std::string& was, const std::vector<Edit>& edits);

// Where a caret at `at` (a byte of `was`) belongs afterwards: behind the
// character it was behind, or, with a space there, in front of the one it was
// in front of.
std::size_t place_after(const std::string& was, const std::vector<Edit>& edits, std::size_t at);

// Which lines of `now` differ from `was`. A text ending in a newline has an empty
// last line, as in the editor. Exact, spacing too. Far too different to match up:
// one change from the first to the last. Takes a moment on a big text.
struct LineChange {
    int line = 1, lines = 0;      // 1-based, of `now`; 0 lines: something was taken out before `line`
    int gone = 0;                 // how many of `was` they replace; 0: these are new
    bool operator==(const LineChange&) const = default;
};
std::vector<LineChange> changed_lines(const std::string& was, const std::string& now);

}  // namespace naomi::core
