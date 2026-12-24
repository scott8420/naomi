#pragma once
#include "core/Proc.hpp"
#include "core/Search.hpp"   // Edit

#include <functional>
#include <optional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Formatters -- which program tidies which language, what to ask of it, and
// what to make of its answer. We write no formatters: each language's own
// standard one does the work, as a separate program.
//
// The project's own settings win. Without any, the tool is told to indent the
// way the file already does.
//
// An answer is only taken if it can be trusted: the tool said it went well, it
// is text, it isn't empty, and (JSON) it still says the same thing.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

struct Formatter {
    std::string id;                          // "cpp": its switch is "format_on_save.cpp"
    std::string title;                       // "C and C++"
    std::vector<std::string> languages;      // GtkSourceView's ids
    std::string tool;                        // "" is ours: spaces at line ends, the final newline
    std::string fedora, debian, arch;        // the line that installs it
    bool on_save = false;                    // the switch, until it is chosen
};
const std::vector<Formatter>& formatters();   // the last one is for everything else

// Null where spaces mean something (a patch, a .csv), so nothing may touch them.
const Formatter* formatter_for(const std::string& language, const std::string& path);

// "sudo dnf install jq". `os_release` is what /etc/os-release says.
std::string install_line(const Formatter& f, const std::string& os_release);

// ── on save ────────────────────────────────────────────────────────────────
std::string on_save_key(const Formatter& f);                                      // in Settings: "yes" or "no"
bool on_save_switch(const Formatter& f, const std::optional<std::string>& chosen);
// The switch, and for C and C++ also a .clang-format in the project. Without one
// a save would rewrite the whole file to somebody else's taste.
bool formats_on_save(const Formatter& f, const std::optional<std::string>& chosen, const std::string& path);

// ── formatting ─────────────────────────────────────────────────────────────
struct FormatJob {
    const Formatter* with = nullptr;
    std::string path;                        // "" if it has none yet
    std::string language;
    std::string text;
    bool        mixed = false;               // its line endings are, and the text has them as they are
    std::chrono::milliseconds timeout{30000};
};
struct Formatted {
    enum class End { Changed, Same, Missing, Failed, Stopped };   // Missing: the tool is not installed
    End               end = End::Failed;
    std::string       why;                   // of Failed: what the tool said
    std::vector<Edit> edits;                 // of Changed: to job.text
};
Formatted format(const FormatJob& job, const std::function<bool()>& stop = {});   // waits: call it from a thread

// ── the pure halves (tested on their own) ──────────────────────────────────
Command format_command(const FormatJob& job, const std::string& program);
std::string trim_ends(const std::string& text, bool markdown);   // spaces at line ends. Markdown: two there are a line break
std::string tidy(const std::string& text, bool markdown);        // that, and the final newline
std::optional<int> indent_of(const std::string& text);      // spaces, 0 for tabs, nothing if it has none
bool same_json(const std::string& a, const std::string& b); // apart from spacing and ways of writing the same thing

}  // namespace naomi::core
