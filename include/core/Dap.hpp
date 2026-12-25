#pragma once
#include "core/Talk.hpp"

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Dap -- one program being debugged: gdb, spoken to in its own DAP mode
// (gdb 14 and later). It is told where to stop, and to run, pause and step; it says
// where the program is, and what its variables are worth (by DapLook.py, which it is given).
//
// Nothing here waits. All the JSON is made and read on gdb's thread, and what came
// of it is in now(). What gdb says isn't believed further than it has to be: a line
// it doesn't know is no line, and a gdb that hangs is stopped with its program.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

class Dap {
public:
    struct Program {
        std::vector<std::string> args;       // the program, whole path, and what it is given
        std::vector<std::string> env;        // "NAME=value", all of it
        std::string              folder;     // where it runs
    };
    using Stops = std::map<std::string, std::vector<int>>;   // path -> the lines to stop at, from 1

    enum class State {
        Starting,       // gdb is, and reads the program
        Running,
        Stopped,        // it stands still, at `frames`
        Ended,          // the program has, or gdb. Nothing comes after this
    };
    struct Frame {                           // a call on the stack
        std::string name;                    // the function
        std::string path;                    // "" if gdb doesn't know, or the file isn't here
        int         line = 0;
    };
    struct Bound {                           // what became of a line asked for
        bool known = false;                  // gdb found code for it
        int  line = 0;                       // where: it may be further down
        bool operator==(const Bound&) const = default;
    };
    struct Var {                             // a row of what is known where it stands
        enum class Kind {
            Here,           // an argument or a variable of the function
            Watch,          // one of Look::watches
            Returned,       // what the function just stepped out of gave back
            Late,           // a variable whose line isn't reached yet: it has no value
            More,           // not all of its parent's are here: Look::open asks for them
        };
        std::string name, value, type;
        std::string path;                    // which one it is, at the next stop too
        Kind        kind = Kind::Here;
        int         depth = 0;               // inside the one above it that has less
        bool        wrong = false;           // `value` says why there is none
        bool        opens = false, open = false;   // there is something in it; and it follows
        bool        changed = false;         // since it stood still the last time
        bool operator==(const Var&) const = default;
    };
    struct Look {                            // what is to be shown of it
        std::vector<std::string>   watches;  // expressions
        std::map<std::string, int> open;     // by path; how many of what is in it
        int stop = 0, frame = -1;            // this call of the stack, at this stop (Now::stops); else the default
    };
    struct Now {
        State              state = State::Starting;
        int                stops = 0;        // how many times it has stopped: news, though all else is the same
        std::string        reason;           // of Stopped: DAP's word, "breakpoint", "step", "pause", "signal"...
        int                signal = 0;       // of "signal"; or what ended it
        std::vector<Frame> frames;           // of Stopped, the innermost first
        int                at = 0;           // the frame looked at: at first, the innermost whose file is here
        std::shared_ptr<const std::vector<Var>> vars;   // there. Null: gdb is still reading them
        std::map<std::pair<std::string, int>, Bound> bound;   // by path and line, as asked for
        std::optional<int> code;             // of Ended: its exit code, if it came to that
        std::string        trouble;          // of Ended: a sentence, if it wasn't the program's own doing
    };

    // `news` is called from the thread, or from step(): there is something new in now().
    // `patience`: how long gdb may take to begin, and to end once told to.
    Dap(Command gdb, Program program, Stops stops, std::function<void()> news,
        std::chrono::milliseconds patience = std::chrono::seconds(30));
    ~Dap();                                  // gdb ends, and the program with it

    void stop_at(Stops stops);               // all of them, in place of those before
    void look(Look what);                    // from now on, at each stop. Nothing is changed in the program by it
    enum class Step { Go, Over, In, Out };
    bool step(Step how);                     // false: it isn't standing still
    bool pause();                            // false: it isn't running
    void end();                              // the program is stopped, for good

    Now now() const;

private:
    struct Inside;
    std::unique_ptr<Inside> m;
};

// The command for `gdb` itself. `tty`: the terminal the program reads and writes.
Command gdb_command(const std::string& gdb, const std::string& tty);
// "SIGSEGV (Segmentation fault)"
std::string signal_words(int signal);
// A function's name without what is in <...>: "std::sort"
std::string short_call(const std::string& name);
// gdb before 16 takes the program's name as it would be typed at its prompt.
std::string typed_for_gdb(const std::string& path, int major);

}  // namespace naomi::core
