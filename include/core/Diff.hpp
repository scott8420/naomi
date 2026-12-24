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

}  // namespace naomi::core
