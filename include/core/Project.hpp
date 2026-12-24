#pragma once
#include <optional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Project -- what the open folder can be asked to do: its own build.sh, its
// selftest, its install.sh. Naomi runs the project's scripts and makes up none.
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

Job released(Job install);                 // the same, with --release

}  // namespace naomi::core
