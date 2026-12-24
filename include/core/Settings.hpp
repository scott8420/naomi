#pragma once
#include "core/Undo.hpp"

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Settings -- the app's own choices, by name, in settings.json. It is the
// store behind the undo journal: choosing goes through Journal::run and nothing
// else writes (put() counts a write made with the door shut, as Stones does).
//
// The file is also yours. Saving changes only the settings chosen here, leaves
// anything else in it alone, and refuses to touch a file it can't read.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

class Settings {
public:
    using Id    = std::string;
    using Value = std::string;

    // ── the journal's contract ──────────────────────────────────────────────
    std::optional<std::string> get(const Id& id) const;
    void put(const Id& id, const std::optional<std::string>& v);

    void set_door(std::function<bool()> open) { m_door = std::move(open); }
    int  strays() const { return m_strays; }
    void set_on_change(std::function<void(const Id&)> f) { m_changed = std::move(f); }

    // Not choices, so not undoable. A missing file is a first run, not an error.
    bool load(const std::string& file, std::string& why);
    bool save(const std::string& file, std::string& why) const;

private:
    std::map<Id, std::string>      m_values;
    std::set<Id>                   m_chosen;    // put() since load: what save() writes
    int                            m_strays = 0;
    std::function<bool()>          m_door;
    std::function<void(const Id&)> m_changed;
};

using Choices = Journal<Settings>;

// ── the verbs: every choice the app offers ─────────────────────────────────
namespace choices {
inline constexpr const char* kPalette = "palette";

bool palette(Choices& j, Settings& s, const std::string& id, const std::string& title);

// The selftest walks this. A new verb goes in with the button that calls it.
struct Verb {
    std::string name;
    std::function<void(Choices&, Settings&)> run;
};
const std::vector<Verb>& verbs();
}  // namespace choices

}  // namespace naomi::core
