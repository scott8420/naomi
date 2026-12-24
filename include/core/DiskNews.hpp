#pragma once
#include "core/TextFile.hpp"

#include <cstdint>
#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// core/DiskNews -- an open file, and something else wrote to it: what to do.
// The rule: your unsaved text is never replaced without asking, and a tab never
// passes for saved while the disk says otherwise.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

enum class News {
    Nothing,      // the disk is as it was, or can't be read just now (saving will say so)
    Agree,        // the disk has exactly the tab's text: that is saved, then
    Reload,       // it changed, and the tab has nothing unsaved
    Ask,          // it changed, and the tab has
    Gone,         // deleted or moved
    NotText,      // it changed into something that can't be shown; `why`
};

// `was`: the file as the tab last knew it. `now` is filled for Agree, Reload and
// Ask; for NotText only its stamp.
News disk_news(const std::string& path, const Stamp& was, const std::string& mine, bool unsaved, TextFile& now, std::string& why);

// Has anything written to it at all? One stat, so it can be asked of every tab.
struct Glance {
    std::uint64_t device = 0, inode = 0, size = 0;
    std::int64_t  seconds = 0, nanos = 0, changed = 0, changed_nanos = 0;
    bool operator==(const Glance&) const = default;
};
Glance glance(const std::string& path);   // not there: all noughts

}  // namespace naomi::core
