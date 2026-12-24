#pragma once
#include "core/Search.hpp"
#include "core/TextFile.hpp"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Contents -- replacing inside files, as a store behind the undo journal
// (core/Choices). A record is one file and its edits; its value says which side
// of them the file is on: "found" or "replaced". So put() does the replace and
// its undo, and keeps only what changed, not whole files.
//
// The promise: a file is written only if its text is, to the byte, the one the
// edits were worked out for (or, undoing, the one they made). Anything else was
// changed since, and is left alone with a sentence in trouble().
//
// A file open in a tab changes in the tab as well. If the tab has unsaved text
// then ONLY the tab changes: saving it stays yours to do.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

// What a tab has for a path. `apply` puts the edits in its text; with `saved`,
// that text is now also what is on the disk.
struct OpenText {
    std::string text;
    bool        unsaved = false;
    Format      format;
    Stamp       stamp;
    std::function<void(const std::vector<Edit>&, const std::optional<Stamp>& saved)> apply;
};

class Contents {
public:
    using Id    = std::string;     // "text/12"
    using Value = std::string;

    static constexpr const char* kFound    = "found";
    static constexpr const char* kReplaced = "replaced";

    // ── the journal's contract ──────────────────────────────────────────────
    std::optional<std::string> get(const Id& id) const;
    void put(const Id& id, const std::optional<std::string>& v);

    void set_door(std::function<bool()> open) { m_door = std::move(open); }
    int  strays() const { return m_strays; }
    // Which tab has this file, if one does.
    void set_open_texts(std::function<std::optional<OpenText>(const std::string& path)> f) { m_open = std::move(f); }

    void set_on_change(std::function<void()> f) { m_changed = std::move(f); }   // after each file changed

    // A record, before the verb runs. `text`: the stamp of the text the edits are for.
    Id edits(const std::string& path, const Stamp& text, std::vector<Edit> edits);

    std::string trouble();         // what went wrong since last asked, a line for each file; "" is nothing
    int         left_unsaved();    // files changed only in their tab since last asked

    static bool is_id(const std::string& id) { return id.starts_with("text/"); }

private:
    struct Record {
        std::string       path;
        Stamp             before, after;
        std::vector<Edit> edits;
        bool              replaced = false;
    };
    bool change(const Record& r, bool forward, Stamp& made, std::string& why);

    std::map<Id, Record>     m_records;
    int                      m_next = 1;
    int                      m_strays = 0;
    int                      m_unsaved = 0;
    std::vector<std::string> m_trouble;
    std::function<bool()>    m_door;
    std::function<void()>    m_changed;
    std::function<std::optional<OpenText>(const std::string&)> m_open;
};

}  // namespace naomi::core
