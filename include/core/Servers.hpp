#pragma once
#include "core/BuildLog.hpp"   // Severity

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Servers -- which program knows which language, what it needs to know about a
// file before it can be believed, and when to stop starting one that keeps falling
// over. One row for each language; talking to them is core/Lsp, the same for all.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

struct Server {
    // A program it finds what is wrong with. Without it the server runs, and says that
    // nothing is wrong, whatever there is.
    struct Needs {
        std::string program;                 // "" if it needs none
        std::string fedora, debian, arch;    // the line that installs it
        std::vector<std::string> modules;    // Python's: any of these will do, where the server itself would find it
    };
    std::string id, title;                   // "clangd", "C and C++"
    std::vector<std::string> languages;      // GtkSourceView's ids
    std::string program;
    std::vector<std::string> args;
    std::string fedora, debian, arch;        // the line that installs it
    std::string files;                       // what its files are called, for core/Search's in_filter
    std::vector<std::string> leads;          // a name is awaited after these: "->"
    std::string letters;                     // what a name may have in it besides letters, digits and _
    Needs       needs;
    bool        flags = false;               // it must be told how a file is built (below)
    bool        remembers = true;            // what was in a file that isn't open, and doesn't see it change
    bool        told = false;                // but it can be told that one did (Lsp::written)
};
const std::vector<Server>& servers();
const Server* server_for(const std::string& language);      // null: Naomi knows none
// "C, C++, Go and Python": all that `servers()` know.
std::string known_languages();
// Is what it needs there? `program`: where the server is. Asks another program, so call
// it from a thread.
bool has_needs(const Server& s, const std::string& program, const std::function<bool()>& stop = {});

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
// What that file is about: the folder it is in, or the one above its build/.
std::string project_root(const std::string& flags);
// clangd reads the whole project when it has a compile_commands.json, and keeps what it
// found in PROJECT/.cache/clangd. "" if it won't.
std::string index_folder(const std::string& flags);
// So that git doesn't take that for part of the project: the folder gets a .gitignore of
// its own, and the project's stays as it is. Nothing happens outside a repository.
void hide_from_git(const std::string& index_folder);
// Was any of these files (Server::files) below `root` written since? clangd reads one
// that isn't open only once, so then it must start afresh. `but`: the ones it is told of.
bool written_since(const std::string& root, const std::string& files, std::filesystem::file_time_type when,
                   const std::set<std::string>& but, const std::function<bool()>& stop = {});
// Every one of `files` below `root`, and when it was written; and what is new, changed
// or gone from one time to the next, by its whole path.
using Written = std::map<std::string, std::filesystem::file_time_type>;
Written files_written(const std::string& root, const std::string& files, const std::function<bool()>& stop = {});
struct Change {
    enum class What { New = 1, Written = 2, Gone = 3 };   // LSP's numbers
    std::string path;
    What        what = What::Written;
    bool operator==(const Change&) const = default;
};
std::vector<Change> changes(const Written& before, const Written& now);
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
