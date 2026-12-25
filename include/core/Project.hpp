#pragma once
#include <optional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Project -- what the open folder is, and can be asked to do: the parts of a
// `<name>-project`, its papers, its own build.sh, selftest and install.sh. Naomi
// runs the project's scripts and makes up none.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

struct Job {
    std::string              title;        // "Build"
    std::string              shown;        // "./build.sh", as you would type it
    std::vector<std::string> args{};       // the program, whole path, and what it is given
    std::string              missing{};    // a sentence, if it can't be run yet
    bool                     reads_files = false;   // it uses the source files, so they are saved first
};

struct Project {
    std::string        folder;             // where it all runs; "" if there is nothing to run
    std::optional<Job> build, selftest, install;
    bool               has_release = false;         // install.sh knows --release
    bool any() const { return build || selftest || install; }
};

// Looks in the folder itself, then in `<name>` inside a `<name>-project`, then
// upwards as far as the top of the repository.
Project find_project(const std::string& root);

// `line`, as typed in a terminal, in place of its build.sh: in the project's code, or `root`. No
// shell reads it. An empty one changes nothing.
Project built_with(Project p, const std::string& root, const std::string& line, const std::string& home);

Job released(Job install);                 // the same, with --release

// ── A `<name>-project`: not a repository, but the folder around one ────────
enum class Part { None, Code, Docs, Scripts, Backups };

struct Layout {
    std::string name;                         // "naomi" of naomi-project; "" = it is no such folder
    std::string code, docs, scripts, backups; // whole paths; "" = there is none
    Part part(const std::string& path) const; // what one of its folders is
    explicit operator bool() const { return !name.empty(); }
};
// Only with the code in it, and not if it is a repository itself.
Layout find_layout(const std::string& folder);

// ── HANDOFF, RULES and ARC ─────────────────────────────────────────────────
struct Paper {
    std::string id, title, file;              // "handoff", "Handoff", "HANDOFF.md"
};
const std::vector<Paper>& papers();
// Where it is, for whoever has `root` open; "" = nowhere. In the folder and its
// docs/, then upwards: to the top of the repository, and the project around that.
std::string find_paper(const std::string& root, const Paper& paper);
std::vector<std::string> paper_folders(const std::string& root);   // where that looks, in order

}  // namespace naomi::core
