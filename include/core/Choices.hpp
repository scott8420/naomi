#pragma once
#include "core/Contents.hpp"
#include "core/DebugPlan.hpp"
#include "core/Files.hpp"
#include "core/Formatters.hpp"
#include "core/Languages.hpp"
#include "core/Settings.hpp"
#include "core/Undo.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Choices -- everything the app does that isn't typing, behind one undo
// journal: settings (the palette, the font, what is formatted on save; yours, or the open project's), files (new, rename, duplicate, Trash), what
// is in them (replace in the folder, renaming in the code), the language one is coloured as, and the breakpoints. One Ctrl+Z walks back through them all, in
// the order they happened.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

// The journal's store: hands each record to the one that keeps it.
class Desk {
public:
    using Id    = std::string;
    using Value = std::string;
    Desk(Settings& s, Files& f, Contents& c, Languages& l, DebugPlan& p)
        : settings(s), files(f), contents(c), languages(l), plan(p) {}

    std::optional<std::string> get(const Id& id) const {
        return Files::is_id(id) ? files.get(id) : Contents::is_id(id) ? contents.get(id)
             : Languages::is_id(id) ? languages.get(id) : DebugPlan::is_id(id) ? plan.get(id) : settings.get(id);
    }
    void put(const Id& id, const std::optional<std::string>& v) {
        if (Files::is_id(id)) files.put(id, v);
        else if (Contents::is_id(id)) contents.put(id, v);
        else if (Languages::is_id(id)) languages.put(id, v);
        else if (DebugPlan::is_id(id)) plan.put(id, v);
        else settings.put(id, v);
    }

    Settings& settings;
    Files&    files;
    Contents& contents;
    Languages& languages;
    DebugPlan& plan;
};

using Choices = Journal<Desk>;

// ── the verbs: every choice the app offers ─────────────────────────────────
// Each is true if a step was kept. A file verb that is false says why in
// Files::trouble(); replace may do some files and not others, and
// Contents::trouble() names those.
namespace choices {
inline constexpr const char* kPalette = "palette";
inline constexpr const char* kFont    = "font";       // "JetBrains Mono 12"; nothing: the desktop's own, at 11
inline constexpr const char* kShowAll = "show_all";   // "yes": the tree shows build and .git too
inline constexpr const char* kWrap    = "wrap";       // "no": long lines run past the right edge
inline constexpr const char* kCheckTyping = "check_typing";   // "no": errors aren't marked while typing
inline constexpr const char* kIndent  = "indent";     // "2", "tab": where neither the file nor an .editorconfig says; nothing: 4 spaces
inline constexpr const char* kBuild   = "build";      // a project's: what Build runs, as typed; nothing: its build.sh
inline constexpr const char* kOfferTyping = "offer_typing";   // "no": names are offered only on Ctrl+Space

bool palette(Choices& j, Desk& d, const std::string& id, const std::string& title);
bool font(Choices& j, Desk& d, const std::optional<std::string>& name);
bool show_all(Choices& j, Desk& d, bool on);
bool wrap(Choices& j, Desk& d, bool on);
bool check_typing(Choices& j, Desk& d, bool on);
bool offer_typing(Choices& j, Desk& d, bool on);
bool indent(Choices& j, Desk& d, const std::optional<std::string>& how);
bool build_line(Choices& j, Desk& d, const std::string& line);      // only while a project is open
bool format_on_save(Choices& j, Desk& d, const Formatter& f, bool on);
// `file`: its path, or a tab's name for itself. `id` nothing: whatever its name says.
bool language(Choices& j, Desk& d, const std::string& file, const std::optional<std::string>& id, const std::string& title);
// Sets one there, or takes away what is there.
bool breakpoint(Choices& j, Desk& d, const std::string& path, int line);
bool no_breakpoints(Choices& j, Desk& d);              // all of them, in every file
// What is to be debugged in this folder, as it was typed.
bool run_line(Choices& j, Desk& d, const std::string& folder, const std::string& line);
// An expression whose value is shown there; false: it is already. And not any more.
bool watch(Choices& j, Desk& d, const std::string& folder, const std::string& what);
bool unwatch(Choices& j, Desk& d, const std::string& folder, const std::string& what);
bool new_file(Choices& j, Desk& d, const std::string& path);
bool new_folder(Choices& j, Desk& d, const std::string& path);
bool rename(Choices& j, Desk& d, const std::string& from, const std::string& to);
bool duplicate(Choices& j, Desk& d, const std::string& from, const std::string& to);
bool trash(Choices& j, Desk& d, const std::string& path);

struct FileEdits { std::string path; Stamp text; std::vector<Edit> edits; };
bool replace(Choices& j, Desk& d, const std::string& what, const std::string& with, std::vector<FileEdits> files);
// The same for a name in the code: in all of them, or, if one can't be, in none.
bool rename_symbol(Choices& j, Desk& d, const std::string& was, const std::string& now, std::vector<FileEdits> files);

// The selftest walks this, in a folder that holds "a.txt" and where "old" is watched. A new verb goes in
// with the button that calls it.
struct Verb {
    std::string name;
    std::function<void(Choices&, Desk&, const std::string& folder)> run;
    bool only_in_project = false;
};
const std::vector<Verb>& verbs();
}  // namespace choices

}  // namespace naomi::core
