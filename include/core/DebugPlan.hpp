#pragma once
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/DebugPlan -- what is to be debugged, and where it is to stop: the
// breakpoints, and for each folder the program as you typed it and what you watch. A store behind the
// undo journal, kept in ~/.local/share/naomi/debug.json. Talking to gdb is
// core/Dap's.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

class DebugPlan {
public:
    using Id    = std::string;     // "stop:7", "run:/home/s/naomi", "watch:/home/s/naomi"
    using Value = std::string;     // "120 /home/s/main.cpp", "./build/naomi --help", "m_tab\nargc + 1"

    struct Stop {
        int         id = 0;        // for this run of Naomi
        std::string path;
        int         line = 1;
        bool operator==(const Stop&) const = default;
    };

    static Id   run_id(const std::string& folder) { return "run:" + folder; }
    static Id   watch_id(const std::string& folder) { return "watch:" + folder; }
    static Id   stop_id(int id) { return "stop:" + std::to_string(id); }
    static bool is_id(const Id& id) { return id.starts_with("run:") || id.starts_with("watch:") || id.starts_with("stop:"); }
    static Value stop_value(const std::string& path, int line) { return std::to_string(line) + " " + path; }
    int new_stop() { return ++m_last; }      // a number for one that is about to be

    // ── the journal's contract ──────────────────────────────────────────────
    std::optional<std::string> get(const Id& id) const;
    void put(const Id& id, const std::optional<std::string>& v);
    void set_door(std::function<bool()> open) { m_door = std::move(open); }
    int  strays() const { return m_strays; }
    void set_on_change(std::function<void(const Id& id, const std::string& path)> f) { m_changed = std::move(f); }

    const std::map<int, Stop>& stops() const { return m_stops; }
    std::vector<Stop> of(const std::string& path) const;                 // in the order of their lines
    std::vector<int>  at(const std::string& path, int line) const;       // their ids
    std::string run_line(const std::string& folder) const { return get(run_id(folder)).value_or(""); }

    std::vector<std::string> watches(const std::string& folder) const;   // expressions, in the order they were added

    // ── what follows from elsewhere: no choice of its own ───────────────────
    bool settle(int id, int line);                                       // its text has moved; true: it had
    void moved(const std::string& from, const std::string& to);          // a file, or a folder of them

    void load(const std::string& file);      // nothing there, or nonsense: none
    bool save(const std::string& file, std::string& why) const;

private:
    std::map<int, Stop>                m_stops;
    std::map<std::string, std::string> m_runs, m_watches;   // by folder; the second a line for each
    int                                m_last = 0;
    int                                m_strays = 0;
    std::function<bool()>              m_door;
    std::function<void(const Id&, const std::string&)> m_changed;
};

// ── the program ────────────────────────────────────────────────────────────
// A line as you would type it in a shell: NAME=value first, 'quotes', "quotes", \ and
// a ~ at the start of a word. Nothing else is special, for no shell reads it.
struct RunLine {
    std::vector<std::pair<std::string, std::string>> env;
    std::vector<std::string> args;           // as typed: args[0] may be a name in the folder
    std::string why;                         // a sentence, if it makes no sense
};
RunLine parse_run_line(const std::string& line, const std::string& home);
std::string quoted_word(const std::string& word);      // the way back

struct Built {
    enum class Kind { None, NotAllowed, Script, Program };   // None: no such file. Script: not a compiled one, whatever it is
    Kind kind = Kind::None;
    bool library = false;                    // of Program: it can't be started
    bool lines = false;                      // it says which line is where: built with -g
};
Built look_at_program(const std::string& path);

// The programs built in `folder`, as you would type them there: "./build/naomi". The
// one most likely meant first.
std::vector<std::string> built_programs(const std::string& folder);

// Can gdb stop in this language? GtkSourceView's id.
bool can_stop_in(const std::string& language);

}  // namespace naomi::core
