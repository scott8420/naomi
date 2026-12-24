#pragma once
#include "core/Project.hpp"

#include <cstddef>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Workspace -- the open folder: what is in it, what is left out, and which
// rows the tree shows. It only ever reads the disk; the verbs that change it
// are in core/Files.
//
// The tree is a flat list of the rows that are showing, not a tree of widgets.
// A folder is read when it is expanded, so opening / costs one listing.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

struct Entry {
    std::string name;
    bool        folder = false;   // a link to a folder counts
    bool operator==(const Entry&) const = default;
};

// .git, .cache, build and build-*; with `show_all` they are shown. Naomi's own
// half-written files (core/TextFile) never are.
bool hidden_entry(const std::string& name, bool folder, bool show_all);

// "file2" before "file10", capitals beside small letters.
bool name_before(const std::string& a, const std::string& b);

// Folders first. False, with a sentence, if it can't be read.
bool list_folder(const std::string& path, bool show_all, std::vector<Entry>& out, std::string& why);

// Is `path` inside `folder` (or the folder itself)? By name only.
bool is_inside(const std::string& path, const std::string& folder);
// What `path` is called once `from` has become `to`; unchanged if it isn't in it.
std::string moved_path(const std::string& path, const std::string& from, const std::string& to);

// Every file below `root`, as "src/main.cpp". Links to folders are not followed
// (they can go round). Stops at `max` and says so in `cut`; `stop` is asked often.
inline constexpr std::size_t kMaxFiles = 100000;
std::vector<std::string> all_files(const std::string& root, bool show_all, bool& cut,
                                   const std::function<bool()>& stop = {}, std::size_t max = kMaxFiles);

class FolderTree {
public:
    struct Row {
        std::string path;
        std::string name;
        int         depth = 0;
        bool        folder = false;
        bool        expanded = false;
        Part        part = Part::None;     // of a `<name>-project`: these come first, the code before all
        bool operator==(const Row&) const = default;
    };

    void open(const std::string& root);    // "" closes it
    const std::string& root() const { return m_root; }
    void show_all(bool on);
    bool showing_all() const { return m_all; }
    const Layout& layout() const { return m_layout; }         // of the root

    const std::vector<Row>& rows() const { return m_rows; }
    int  find(const std::string& path) const;                 // its row, or -1

    // False, with a sentence, if the folder can't be read; it stays shut.
    bool expand(const std::string& path, std::string& why);
    void collapse(const std::string& path);
    // Expands what is above it. False if the tree leaves it out.
    bool reveal(const std::string& path);
    void moved(const std::string& from, const std::string& to);   // an expanded folder keeps its state
    bool refresh();                         // reads the disk again; false if the root is gone

    std::vector<std::string> watched() const;                 // the root and every folder that is showing its contents
    std::vector<std::string> expanded() const;                // for the session
    void set_expanded(const std::vector<std::string>& paths);

private:
    void build();
    void add(const std::string& folder, int depth);

    std::string           m_root;
    bool                  m_all = false;
    Layout                m_layout;
    std::set<std::string> m_expanded;       // may name folders that are gone: they come back open
    std::vector<Row>      m_rows;
};

}  // namespace naomi::core
