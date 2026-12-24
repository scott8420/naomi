#pragma once
#include "ComparePane.hpp"
#include "EditorPane.hpp"
#include "DiskWatch.hpp"
#include "FormatRun.hpp"
#include "NoticeBar.hpp"
#include "core/DiskNews.hpp"
#include "core/Document.hpp"
#include "core/TextFile.hpp"
#include "widgets/Widgets.hpp"

#include <functional>
#include <memory>
#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// Tab -- one open file: its text, what came with it from disk, and its place
// in the tab strip. The Shell owns the tabs and does everything to them.
//
// A tab brought back from last time is ASLEEP: it knows its path and its place
// and reads the file when it is first looked at, so forty tabs start as fast
// as one.
//
// Held by shared_ptr because a dialog's answer can come after the tab is gone.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

struct Tab {
    Tab();

    const int      number;        // this run's: 1, 2, 3
    core::DocState doc{true, "", false};
    core::Format   format;        // came with the file, goes back with it on save
    core::Stamp    stamp;
    bool           asleep = false;
    bool           preview_web = false;   // scripts and the web are on in its preview
    bool           reading = false;       // its page is shown, whatever the switch says: it was opened to be read
    int            asleep_line = 1, asleep_column = 1;

    // The disk (Shell_disk.cpp)
    core::Glance   seen;                  // the file, when last looked at
    bool           parted = false;        // no text in its undo list is what the disk has: unsaved, however far undone
    bool           gone = false;          // it is not there any more
    bool           waited = false;        // it looked gone, and was given a moment
    std::string    kept;                  // where its unsaved text is, if it has any
    bool           keep_due = false;      // it changed since
    std::size_t    kept_size = 0;

    // git (Shell_git.cpp): its text in the last commit, and of which commit and name that is
    std::shared_ptr<const std::string> last_commit;
    std::string    last_commit_key;
    core::Format   last_commit_format;    // it came with
    std::string    last_commit_why;       // why there is none

    // Compared with that (Shell_compare.cpp): asked for, and then in the text's place
    bool           comparing = false;
    std::unique_ptr<ComparePane> compare;
    void focus_text();            // whichever of the two is there
    void wear();

    int line() const   { return asleep ? asleep_line : pane.line(); }
    int column() const { return asleep ? asleep_column : pane.column(); }
    bool blank() const;           // Untitled with nothing in it: the next file may take its place

    void paint(const std::string& title);

    widgets::Box   page;          // the notice over the text: what the strip switches between
    NoticeBar      notice;
    EditorPane     pane;
    widgets::Box   head;          // what the strip shows
    widgets::Label dot;           // unsaved
    widgets::Label name;
    widgets::Button shut;
    std::function<void()> on_shut;   // the x, or a middle click
    DiskWatch      watch;
    FormatRun      format_run;    // its answer keeps the tab alive: stop() when the tab goes
};

using TabPtr = std::shared_ptr<Tab>;

}  // namespace naomi
