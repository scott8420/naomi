#pragma once
#include <chrono>
#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Proc -- the one door for running another program.
//
// Arguments are a list and no shell ever sees them, so a file named
// `a; rm -rf x.cpp` is just a file. Text goes in, text comes out; it can be
// stopped, and it is stopped when its time is up, with whatever it started.
//
// run() waits, so call it from a thread, never the main loop.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

struct Command {
    std::vector<std::string> args{};                       // args[0] is the program: a path, or a name on PATH
    std::string folder{};                                  // to run it in; "" is ours
    std::string input{};                                   // its stdin
    std::vector<std::pair<std::string, std::string>> env{};  // on top of ours
    std::chrono::milliseconds timeout{30000};
    std::size_t max_output = 256u * 1024 * 1024;           // stdout and stderr together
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

// Where a program is, or "". PATH first, then ~/.local/bin, ~/go/bin and
// ~/.cargo/bin: an app started from the desktop often doesn't have those on
// its PATH, and `go install` and `pip install --user` put things there.
std::string find_program(const std::string& name);

}  // namespace naomi::core
