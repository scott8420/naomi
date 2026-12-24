#pragma once
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Languages -- which files you gave a language by hand, because their name
// says nothing or the wrong thing. A store behind the undo journal, kept in
// ~/.local/share/naomi/languages.json.
//
// A tab with no file yet has a name of its own, "#3": it is remembered for this
// run only, and once it is saved the two names are one, for undo's sake.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

class Languages {
public:
    using Id    = std::string;     // "language:/home/s/notes"
    using Value = std::string;     // GtkSourceView's id, or kPlain

    static constexpr const char* kPlain = "-";   // no colours, on purpose
    static constexpr std::size_t kMost = 500;    // files kept; the longest unchosen go first

    static Id   id_of(const std::string& file) { return "language:" + file; }
    static bool is_id(const Id& id) { return id.starts_with("language:"); }

    // ── the journal's contract ──────────────────────────────────────────────
    std::optional<std::string> get(const Id& id) const;
    void put(const Id& id, const std::optional<std::string>& v);

    void set_door(std::function<bool()> open) { m_door = std::move(open); }
    int  strays() const { return m_strays; }
    void set_on_change(std::function<void(const std::string& file)> f) { m_changed = std::move(f); }

    // ── what follows from elsewhere: no choice of its own ───────────────────
    std::optional<std::string> of(const std::string& file) const;
    void moved(const std::string& from, const std::string& to);      // a file, or a folder of them
    // Saved under a (new) name. `keep`: the name doesn't say, so the choice holds.
    void saved_as(const std::string& file, const std::string& path, bool keep);

    void load(const std::string& path);          // nothing there, or nonsense: none
    bool save(const std::string& path, std::string& why) const;

private:
    std::string real(const std::string& file) const;
    void set(const std::string& file, const std::optional<std::string>& v);

    std::vector<std::pair<std::string, std::string>> m_all;     // the latest at the back
    std::map<std::string, std::string> m_saved;                 // "#3" -> its path
    int                                m_strays = 0;
    std::function<bool()>              m_door;
    std::function<void(const std::string&)> m_changed;
};

// Which of `names` (what it is called, and its id) fit what is typed: those that
// are it, then start with it, then have a word that does, then hold it anywhere.
std::vector<std::size_t> matching_names(const std::vector<std::pair<std::string, std::string>>& names, const std::string& typed);

}  // namespace naomi::core
