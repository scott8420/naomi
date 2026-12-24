#pragma once
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Document -- the DOCUMENT-LIFECYCLE stone (s002, from Noodle s016).
//
// Every document app answers the same questions: is anything open, what is it
// called, has it changed since it was saved, which commands make no sense
// while nothing is open, and what does the window title say. Those answers
// are data, so they live here, GTK-free and selftested; the Shell only paints
// them (the welcome page, the greyed commands, the title) and asks "Save
// changes?" when `dirty` says it must. docs/document-lifecycle.md.
//
// Reading and writing the file is core/TextFile.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

struct DocState {
    bool        open  = false;   // false: no document -- the welcome page is up
    std::string path;            // "" while open = never saved ("Untitled")
    bool        dirty = false;   // unsaved changes ("Save changes?" before losing them)
};

// "build.sh" for /home/s/build.sh, "Untitled" for a never-saved document.
std::string doc_display_name(const DocState& d);

// The window title. Closed: just the app ("Naomi"). Open: "build.sh — Naomi",
// with a leading "• " while there are unsaved changes.
std::string window_title(const std::string& app, const DocState& d);

// The win.* actions (bare names) that need an open document. The Shell greys
// exactly these while the welcome page is up; the selftest checks each one is
// a real registered shortcut action where it has a key.
const std::vector<std::string>& doc_actions();

}  // namespace naomi::core
