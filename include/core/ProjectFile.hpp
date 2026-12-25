#pragma once
#include "core/Session.hpp"
#include "core/Settings.hpp"

#include <set>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/ProjectFile -- name.naomi: a folder, the settings that are this project's
// own, and the tabs it was left with. JSON, and yours to edit:
//
//   { "folder": ".", "settings": { "palette": "harbor" },
//     "tabs": [ { "path": "src/main.cpp", "line": 12 } ] }
//
// The folder is written from where the file is, if it is there or below, and the
// tabs from the folder; so the whole thing can be moved, or cloned elsewhere.
//
// Saving leaves alone what it doesn't know, never touches a file it can't make
// sense of, and writes nothing if nothing is new. Its "folder" stays as it is written there,
// unless there is no such folder.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

inline constexpr const char* kProjectEnding = ".naomi";
bool        is_project_file(const std::string& path);        // by its name alone
std::string project_title(const std::string& file);          // "naomi" of /x/naomi.naomi
std::string project_file_name(const std::string& folder);    // naomi.naomi, for naomi/ and for naomi-project/
std::string with_project_ending(const std::string& path);

struct ProjectFile {
    std::string               folder;           // whole paths, all of them
    Settings::Own             settings;
    std::vector<Session::Tab> tabs;
    int                       active = -1;      // into tabs
    std::vector<std::string>  expanded;         // in the tree
    bool operator==(const ProjectFile&) const = default;
};

// False with a sentence. That the folder is there is not looked at.
bool load_project_file(const std::string& file, ProjectFile& out, std::string& why);

// `chosen`: the settings to write, or take out; those of others in the file stay.
bool save_project_file(const std::string& file, const ProjectFile& p, const std::set<std::string>& chosen, std::string& why);
// A new one, over whatever is there.
bool make_project_file(const std::string& file, const ProjectFile& p, std::string& why);

}  // namespace naomi::core
