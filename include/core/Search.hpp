#pragma once
#include "core/TextFile.hpp"

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Search -- finding, and working out what a replace would change.
//
// One matcher for everything. Finder turns what was typed into ONE regular
// expression (PCRE2, as GLib and GtkSourceView use), and the editor's marks,
// the folder search and both replaces run that same expression, so they can't
// disagree about what a match is.
//
// Nothing here writes a file. A replace is a list of Edits: the editor applies
// them to its text, core/Contents to files.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

struct Query {
    std::string what;
    bool cases = false;      // Naomi is not naomi
    bool word  = false;      // whole words only
    bool regex = false;
    bool operator==(const Query&) const = default;
};

struct Match {
    std::size_t begin = 0, end = 0;      // bytes; never empty
    std::vector<std::string> groups;     // \1, \2, ... of a regular expression
};

struct Edit {
    std::size_t at = 0;                  // bytes, in the text before any of them
    std::string was, now;
    bool operator==(const Edit&) const = default;
};

using Stop = std::function<bool()>;      // asked often, from the searching thread

class Finder {
public:
    // Null, with a sentence, if there is nothing to look for or the regular
    // expression is not one.
    static std::shared_ptr<const Finder> make(const Query& q, std::string& why);
    ~Finder();
    Finder(const Finder&) = delete;
    Finder& operator=(const Finder&) = delete;

    const Query&       query() const   { return m_query; }
    const std::string& pattern() const { return m_pattern; }   // the expression, for GtkSourceView

    // Every match in `text` (valid UTF-8), up to `max`. False, with a sentence,
    // if the expression is too slow for it; what it had found by then stays.
    // Safe from several threads at once.
    bool find(const std::string& text, std::vector<Match>& out, std::string& why,
              const Stop& stop = {}, std::size_t max = static_cast<std::size_t>(-1)) const;

    // Why `with` can't be used ("There is no group 3"), or "".
    std::string replacement_trouble(const std::string& with) const;
    // What a match becomes. In a regular expression \0 to \9 are its groups and
    // \n, \t, \\ what they always are; otherwise it is `with`, as typed.
    std::string replacement(const std::string& was, const std::vector<std::string>& groups, const std::string& with) const;

    // Replace All in one text. A match that would become itself is no edit.
    bool plan(const std::string& text, const std::string& with, std::vector<Edit>& out, std::string& why) const;

private:
    Finder() = default;
    struct Code;
    std::unique_ptr<Code> m_code;
    Query                 m_query;
    std::string           m_pattern;
};

// ── Edits: in order, not overlapping ───────────────────────────────────────
// False if `text` doesn't have what they say was there; `out` is then untouched.
bool apply_edits(const std::string& text, const std::vector<Edit>& edits, std::string& out);
std::vector<Edit> reverse_edits(const std::vector<Edit>& edits);   // from the result, back

// ── The folder ─────────────────────────────────────────────────────────────

struct Hit {
    std::size_t at = 0;
    std::string was;
    std::vector<std::string> groups;
    int  line = 1, column = 1, length = 0;   // 1-based; in characters
    std::string before, after;               // the rest of its line, cut short
    bool on = true;                          // ticked: a replace includes it
};

// Matches in order, as they are listed: with their place and the rest of their line.
std::vector<Hit> describe(const std::string& text, std::vector<Match>&& matches);

struct FileHits {
    std::string      path;
    std::string      shown;                  // below the folder: "src/main.cpp"
    Stamp            text;                   // of the TEXT that was searched
    bool             unsaved = false;        // that was a tab's, not the disk's
    std::vector<Hit> hits;
};

struct SearchJob {
    std::string root;
    bool        show_all = false;            // build and .git too
    std::string only;                        // see in_filter
    std::shared_ptr<const Finder> finder;
    std::map<std::string, std::string> unsaved;   // path -> the text a tab has for it
    std::size_t max = 20000;                 // matches
};

struct SearchTally {
    std::size_t files = 0;                   // read so far
    std::size_t skipped = 0;                 // binary, too big or unreadable
    bool        too_many_files = false, too_many_hits = false;
    std::string why;                         // the expression was too slow somewhere
};

// Files come in the tree's order, each when it is done. Links are left out: a
// file is searched, and replaced in, under its own name only.
SearchTally search_folder(const SearchJob& job, const std::function<void(FileHits&&)>& found,
                          const std::function<void(const SearchTally&)>& progress, const Stop& stop);

std::vector<Edit> plan_file(const FileHits& f, const Finder& finder, const std::string& with);   // the ticked ones

// "*.cpp, *.hpp, src, !third_party": names or folders to look in, ! to leave
// out. With a / it is matched against the whole path. Blank is everything.
bool in_filter(const std::string& filter, const std::string& path);

}  // namespace naomi::core
