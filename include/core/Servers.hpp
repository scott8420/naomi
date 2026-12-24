#pragma once
#include "core/BuildLog.hpp"   // Severity

#include <chrono>
#include <optional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Servers -- which program knows which language, what it needs to know about a
// file before it can be believed, and when to stop starting one that keeps falling
// over. One row for each language; talking to them is core/Lsp, the same for all.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

struct Server {
    std::string id, title;                   // "clangd", "C and C++"
    std::vector<std::string> languages;      // GtkSourceView's ids
    std::string program;
    std::vector<std::string> args;
    std::string fedora, debian, arch;        // the line that installs it
};
const std::vector<Server>& servers();
const Server* server_for(const std::string& language);      // null: Naomi knows none

// What a server found in a text.
struct Fault {
    Severity    severity = Severity::Error;
    int         from = 0, to = 0;            // characters from the start of the text; never none
    int         line = 1;
    std::string message;                     // its first line says it; notes may be below
    std::string code;                        // the server's own name for it
    bool operator==(const Fault&) const = default;
};

// ── Does it know how the file is built? ────────────────────────────────────
// clangd needs the compiler's flags, or it finds errors that aren't there. It looks
// for them where this does: in each folder upwards, and its build/.
// The file that has them (compile_commands.json, compile_flags.txt), "" if none does.
std::string flags_file(const std::string& path);
// Without one: the command it should make do with, "" for its own guess. Its own is an
// older C++ than ours.
std::vector<std::string> guessed_command(const Server& s, const std::string& language, const std::string& path);
// Was the guess good enough? Not if an #include wasn't found: everything said after
// that is about what was in it.
bool guess_failed(const std::vector<Fault>& faults);

// ── One that stops ─────────────────────────────────────────────────────────
// It is started again, each time a little later, and the fourth time in five minutes
// it isn't.
class Falls {
public:
    using Time = std::chrono::steady_clock::time_point;
    std::optional<std::chrono::milliseconds> fell(Time now);    // when to start it again; nothing: leave it
    void forget() { m_falls.clear(); }
private:
    std::vector<Time> m_falls;
};

}  // namespace naomi::core
