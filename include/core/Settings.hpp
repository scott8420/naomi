#pragma once
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Settings -- the app's own choices, by name, in settings.json. It is a
// store behind the undo journal (core/Choices has the verbs): choosing goes
// through Journal::run and nothing else writes (put() counts a write made with
// the door shut, as Stones does).
//
// The file is also yours. Saving changes only the settings chosen here, leaves
// anything else in it alone, and refuses to touch a file it can't read.
//
// An open project (core/ProjectFile) lays its own choices over these. While it is
// open, a choice is the project's; and one that is what yours is anyway isn't kept,
// so a project holds only what differs.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

class Settings {
public:
    using Id    = std::string;
    using Value = std::string;

    // What a project has chosen. A null: the standard, though yours is something else.
    using Own = std::map<Id, std::optional<std::string>>;
    void open_own(Own own) { m_own = std::move(own); m_own_chosen.clear(); }
    void close_own()       { m_own.reset(); m_own_chosen.clear(); }
    bool has_own() const   { return m_own.has_value(); }
    const Own& own() const { static const Own none; return m_own ? *m_own : none; }
    const std::set<Id>& own_chosen() const { return m_own_chosen; }   // since it was opened

    // For the verbs: the record a choice goes to now, and what to put there so that
    // get(id) says `v` from then on.
    Id key(const Id& id) const { return m_own ? "own:" + id : id; }
    std::optional<Value> picture(const Id& id, const std::optional<std::string>& v) const;

    // ── the journal's contract ──────────────────────────────────────────────
    std::optional<std::string> get(const Id& id) const;
    void put(const Id& id, const std::optional<std::string>& v);

    void set_door(std::function<bool()> open) { m_door = std::move(open); }
    int  strays() const { return m_strays; }
    // Told the plain name, whichever of the two it went to.
    void set_on_change(std::function<void(const Id&)> f) { m_changed = std::move(f); }

    // Not choices, so not undoable. A missing file is a first run, not an error.
    bool load(const std::string& file, std::string& why);
    bool save(const std::string& file, std::string& why) const;

private:
    std::map<Id, std::string>      m_values;
    std::set<Id>                   m_chosen;    // put() since load: what save() writes
    std::optional<Own>             m_own;       // nothing: no project is open
    std::set<Id>                   m_own_chosen;
    int                            m_strays = 0;
    std::function<bool()>          m_door;
    std::function<void(const Id&)> m_changed;
};

}  // namespace naomi::core
