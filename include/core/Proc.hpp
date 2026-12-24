#pragma once
#include <chrono>
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Proc -- the one door for running another program.
//
// Arguments are a list and no shell ever sees them, so a file named
// `a; rm -rf x.cpp` is just a file. Text goes in, text comes out; it can be
// stopped, and it is stopped when its time is up, with whatever it started.
//
// Naomi may have been started from a terminal; what it runs has none, so sudo or
// ssh says so instead of asking for a password where nobody is looking.
//
// run() waits, so call it from a thread, never the main loop.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

struct Command {
    std::vector<std::string> args{};                       // args[0] is the program: a path, or a name on PATH
    std::string folder{};                                  // to run it in; "" is ours
    std::string input{};                                   // its stdin
    std::vector<std::pair<std::string, std::string>> env{};  // on top of ours
    std::chrono::milliseconds timeout{30000};              // 0: as long as it takes
    std::size_t max_output = 256u * 1024 * 1024;           // stdout and stderr together

    // With this, both outputs come here as one, in the order they were written, as
    // they are written; Ran has neither, and max_output doesn't count.
    std::function<void(std::string_view)> on_output{};
    // Told to end (SIGTERM), this long to do it, and only then killed: make takes
    // away the file it was half-way through, which would otherwise look finished.
    std::chrono::milliseconds grace{0};
    std::vector<std::string> without{};                    // variables of ours it doesn't get
};

struct Ran {
    enum class End { Exited, NotStarted, Killed, TimedOut, Stopped, TooMuch };
    End         end = End::NotStarted;
    int         code = -1;       // of Exited
    std::string out, err;
    std::string why;             // a sentence, when it is not Exited
    bool ok() const { return end == End::Exited && code == 0; }
};

Ran run(const Command& c, const std::function<bool()>& stop = {});   // stop: asked about 20 times a second

// Starts a program that lives its own life: Naomi may quit and it stays. 0, with a
// sentence, if it can't be started. The caller waits for the pid, or nobody does.
int launch(const std::vector<std::string>& args, std::string& why);

// Where a program is, or "". PATH first, then ~/.local/bin, ~/go/bin and
// ~/.cargo/bin: an app started from the desktop often doesn't have those on
// its PATH, and `go install` and `pip install --user` put things there.
std::string find_program(const std::string& name);

}  // namespace naomi::core
