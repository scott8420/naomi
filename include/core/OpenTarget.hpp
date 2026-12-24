#pragma once
#include <functional>
#include <string>
#include <vector>

// core/OpenTarget -- what `naomi FILE:LINE` means.
//
// "build.sh:20", "main.cpp:120:7" and grep's "main.cpp:120:" all name a place.
// A file that really is called "notes:20" wins over the reading as a line.
namespace naomi::core {

struct OpenTarget {
    std::string path;
    int line = 0;     // 1-based; 0 = not given
    int column = 0;   // 1-based; 0 = not given
};

using Exists = std::function<bool(const std::string&)>;
OpenTarget parse_target(const std::string& arg, const Exists& exists);

// The command line with every file name made absolute. GIO takes "build.sh:20"
// for an address of kind "build.sh" (letters, dots, a colon) and loses it; it
// leaves an absolute path alone. Options and real addresses ("file://...")
std::vector<std::string> absolute_args(const std::vector<std::string>& args, const std::string& cwd);

// "/a/./b/../c.txt" -> "/a/c.txt", so one file has one name in the recents. The
// folder is resolved for real; a file that is itself a link keeps its own name.
std::string tidy_path(const std::string& path);

}  // namespace naomi::core
