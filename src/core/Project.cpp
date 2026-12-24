#include "core/Project.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>

#include <unistd.h>

namespace fs = std::filesystem;

namespace naomi::core {

namespace {

bool is_file(const fs::path& p) { std::error_code ec; return fs::is_regular_file(p, ec); }
bool runs(const fs::path& p)    { return is_file(p) && ::access(p.c_str(), X_OK) == 0; }

std::string slurp(const fs::path& p) {   // scripts are small; anything else is not one
    std::error_code ec;
    if (!is_file(p) || fs::file_size(p, ec) > 4'000'000 || ec) return {};
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

Job script(const std::string& title, const fs::path& file) {
    const auto name = file.filename().string();
    Job j{title, "./" + name, {file.string()}, "", true};
    if (!runs(file)) j.missing = name + " isn't allowed to run. This allows it: chmod +x " + name;
    return j;
}

// `add_executable(naomi_selftest` in the CMakeLists: known before it is built.
std::string selftest_target(const std::string& cmake) {
    const std::string call = "add_executable";
    for (auto at = cmake.find(call); at != std::string::npos; at = cmake.find(call, at + 1)) {
        const auto line = cmake.rfind('\n', at) + 1;   // npos + 1 is the start
        if (cmake.substr(line, at - line).find('#') != std::string::npos) continue;
        auto i = cmake.find_first_not_of(" \t\r\n", at + call.size());
        if (i == std::string::npos || cmake[i] != '(') continue;
        i = cmake.find_first_not_of(" \t\r\n", i + 1);
        if (i == std::string::npos) continue;
        const auto end = std::find_if(cmake.begin() + static_cast<std::ptrdiff_t>(i), cmake.end(), [](unsigned char c) {
            return !(std::isalnum(c) || c == '_' || c == '-' || c == '.' || c == '+');
        });
        const std::string name(cmake.begin() + static_cast<std::ptrdiff_t>(i), end);
        if (name.ends_with("selftest")) return name;
    }
    return {};
}

std::optional<Job> selftest(const fs::path& folder) {
    if (is_file(folder / "selftest.sh")) return script("Selftest", folder / "selftest.sh");
    std::string name = selftest_target(slurp(folder / "CMakeLists.txt"));
    if (name.empty()) {   // the name may be put together there; what was built has it whole
        std::error_code ec;
        std::vector<std::string> found;
        for (fs::directory_iterator it(folder / "build", ec), end; !ec && it != end; it.increment(ec))
            if (const auto n = it->path().filename().string(); n.ends_with("selftest") && runs(it->path())) found.push_back(n);
        if (found.empty()) return std::nullopt;
        name = *std::min_element(found.begin(), found.end());
    }
    const auto file = folder / "build" / name;
    Job j{"Selftest", "./build/" + name, {file.string()}, "", false};
    if (!runs(file)) j.missing = "The selftest isn't built yet: Build makes it";
    return j;
}

Project look(const fs::path& folder) {
    Project p;
    if (is_file(folder / "build.sh"))   p.build = script("Build", folder / "build.sh");
    if (is_file(folder / "install.sh")) {
        p.install = script("Install", folder / "install.sh");
        p.has_release = slurp(folder / "install.sh").find("--release") != std::string::npos;
    }
    p.selftest = selftest(folder);
    if (p.any()) p.folder = folder.string();
    return p;
}

}  // namespace

Project find_project(const std::string& root) {
    if (root.empty()) return {};
    const fs::path here(root);
    if (auto p = look(here); p.any()) return p;
    const std::string name = here.filename().string(), tail = "-project";
    if (name.size() > tail.size() && name.ends_with(tail))
        if (auto p = look(here / name.substr(0, name.size() - tail.size())); p.any()) return p;

    // src/ of a repository: its scripts are at the top. Without a .git there is no
    // telling where the project ends, and a build.sh in a home folder isn't its.
    std::error_code ec;
    fs::path top = here;
    while (!fs::exists(top / ".git", ec)) {
        if (!top.has_relative_path()) return {};
        top = top.parent_path();
    }
    for (fs::path f = here; f != top;) {
        f = f.parent_path();
        if (auto p = look(f); p.any()) return p;
    }
    return {};
}

Job released(Job install) {
    install.args.push_back("--release");
    install.shown += " --release";
    return install;
}

}  // namespace naomi::core
