#pragma once
#include "EditorPane.hpp"
#include "FormatRun.hpp"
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

    core::DocState doc{true, "", false};
    core::Format   format;        // came with the file, goes back with it on save
    core::Stamp    stamp;
    bool           asleep = false;
    bool           preview_web = false;   // scripts and the web are on in its preview
    int            asleep_line = 1, asleep_column = 1;

    int line() const   { return asleep ? asleep_line : pane.line(); }
    int column() const { return asleep ? asleep_column : pane.column(); }
    bool blank() const;           // Untitled with nothing in it: the next file may take its place

    void paint(const std::string& title);

    EditorPane     pane;
    widgets::Box   head;          // what the strip shows
    widgets::Label dot;           // unsaved
    widgets::Label name;
    widgets::Button shut;
    std::function<void()> on_shut;   // the x, or a middle click
    FormatRun      format_run;    // its answer keeps the tab alive: stop() when the tab goes
};

using TabPtr = std::shared_ptr<Tab>;

}  // namespace naomi
