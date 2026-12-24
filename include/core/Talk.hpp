#pragma once
#include "core/Proc.hpp"

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

// ─────────────────────────────────────────────────────────────────────────────
// core/Talk -- a program that is started once and spoken to for as long as it runs:
// a language server. (core/Proc's run() gives a program all of its input at once.)
//
// All of it is on a thread of its own, and nothing here ever waits for the program:
// one that is slow to read is asked for `more` later, one that doesn't answer in
// time is stopped, one that is gone is reported.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

class Talk {
public:
    enum class End { NotStarted, Gone, Wedged, Rubbish };   // Gone: by itself, whatever the reason

    // Called on the thread, one at a time. None may call the Talk's destructor.
    struct Side {
        std::function<bool(std::string_view)> heard;        // what it said, cut anywhere. false: that makes no sense
        std::function<std::string()> more;                  // what to say next, "" for nothing. Asked when all before it
                                                            // has been taken, and again after each wake()
        std::function<std::optional<std::chrono::milliseconds>()> patience;   // how long it may still take to answer;
                                                            // nothing: no answer is owed
        std::function<void(End, const std::string& why)> ended;   // the last call, unless we end it ourselves. `why`: a
                                                            // sentence, and below it what it last wrote on stderr
    };

    Talk(Command c, Side side);          // c's input, timeout and on_output don't count
    ~Talk();                             // it is told to end, and killed half a second later
    Talk(const Talk&) = delete;
    Talk& operator=(const Talk&) = delete;

    void wake();                         // there may be more to say. From any thread

private:
    void live(std::stop_token enough);

    Command      m_command;
    Side         m_side;
    int          m_bell = -1;            // an eventfd
    std::jthread m_thread;               // last: stopped and joined first
};

}  // namespace naomi::core
