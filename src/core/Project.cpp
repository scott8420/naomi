#include "core/Project.hpp"

#include "core/DebugPlan.hpp"   // parse_run_line
#include "core/Proc.hpp"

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

const std::string kTail = "-project";

char low(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
std::string low(std::string s) { for (char& c : s) c = low(c); return s; }

bool is_folder(const fs::path& p) { std::error_code ec; return fs::is_directory(p, ec); }
bool is_repo(const fs::path& p)   { std::error_code ec; return fs::exists(p / ".git", ec); }

std::string project_name(const fs::path& folder) {   // "" = it isn't called NAME-project
    const auto s = folder.filename().string();
    return s.size() > kTail.size() && s.ends_with(kTail) ? s.substr(0, s.size() - kTail.size()) : "";
}

// NAME in NAME-project; Name will do, and so will the only repository there.
std::string code_in(const fs::path& folder) {
    const auto name = project_name(folder);
    if (name.empty()) return {};
    if (is_folder(folder / name)) return (folder / name).string();
    std::vector<std::string> alike, repos;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (!is_folder(it->path())) continue;
        const auto n = it->path().filename().string();
        if (low(n) == low(name)) alike.push_back(it->path().string());
        // The docs may have a repository of their own.
        else if (n != "docs" && n != "scripts" && n != "backups" && is_repo(it->path())) repos.push_back(it->path().string());
    }
    if (!alike.empty()) return *std::min_element(alike.begin(), alike.end());
    return repos.size() == 1 ? repos.front() : "";
}

}  // namespace

Project find_project(const std::string& root) {
    if (root.empty()) return {};
    const fs::path here(root);
    if (auto p = look(here); p.any()) return p;
    if (const auto code = code_in(here); !code.empty())
        if (auto p = look(code); p.any()) return p;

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

Project built_with(Project p, const std::string& root, const std::string& line, const std::string& home) {
    if (root.empty() || line.find_first_not_of(" \t") == std::string::npos) return p;
    if (p.folder.empty()) {
        const auto code = code_in(root);
        p.folder = code.empty() || is_repo(root) ? root : code;
    }
    Job j{"Build", line, {}, "", true};
    const auto typed = parse_run_line(line, home);
    j.args = typed.args;
    if (!typed.why.empty()) j.missing = "The project's build command: " + typed.why;
    else if (j.args.empty()) j.missing = "The project's build command names no program";
    for (const auto& a : j.args)
        if (a == "&&" || a == "||" || a == "|" || a == ";" || a == ">" || a == "&")
            j.missing = "The project's build command is one program: " + a + " would need a shell. Put it in a script, and name that";
    if (j.missing.empty()) {
        fs::path program(j.args[0]);
        if (j.args[0].find('/') != std::string::npos) {
            if (program.is_relative()) program = (fs::path(p.folder) / program).lexically_normal();
            if (!is_file(program)) j.missing = "There is no " + typed.args[0] + " in " + p.folder;
            else if (!runs(program)) j.missing = typed.args[0] + " isn't allowed to run. This allows it: chmod +x " + typed.args[0];
        } else if (const auto found = find_program(j.args[0]); !found.empty()) program = found;
        else j.missing = typed.args[0] + " is not installed, and the project is built with it";
        j.args[0] = program.string();
    }
    if (!typed.env.empty()) {   // NAME=value first
        std::vector<std::string> all = {"/usr/bin/env"};
        for (const auto& [name, value] : typed.env) all.push_back(name + "=" + value);
        all.insert(all.end(), j.args.begin(), j.args.end());
        j.args = std::move(all);
    }
    p.build = std::move(j);
    return p;
}

Job released(Job install) {
    install.args.push_back("--release");
    install.shown += " --release";
    return install;
}

// ── A `<name>-project`, and its papers ─────────────────────────────────────

Part Layout::part(const std::string& path) const {
    if (path.empty()) return Part::None;
    return path == code ? Part::Code : path == docs ? Part::Docs : path == scripts ? Part::Scripts
                                     : path == backups ? Part::Backups : Part::None;
}

Layout find_layout(const std::string& folder) {
    const fs::path here(folder);
    Layout l;
    if (project_name(here).empty() || is_repo(here)) return l;
    l.code = code_in(here);
    if (l.code.empty()) return l;
    l.name = project_name(here);
    const auto part = [&](const char* name) { return is_folder(here / name) && (here / name).string() != l.code ? (here / name).string() : ""; };
    l.docs = part("docs");
    l.scripts = part("scripts");
    l.backups = part("backups");
    return l;
}

const std::vector<Paper>& papers() {
    static const std::vector<Paper> all = {
        {"handoff", "Handoff", "HANDOFF.md"},
        {"rules",   "Rules",   "RULES.md"},
        {"arc",     "Arc",     "ARC.md"},
    };
    return all;
}

std::vector<std::string> paper_folders(const std::string& root) {
    std::vector<std::string> out;
    if (root.empty()) return out;
    const auto add = [&](const fs::path& f) {
        for (const auto& p : {(f / "docs").string(), f.string()})
            if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
    };
    const auto whole = [&](const fs::path& f) {   // true: that was the top
        const auto l = find_layout(f.string());
        if (!l) return false;
        add(f);
        add(l.code);
        return true;
    };
    fs::path f(root);
    add(f);
    const auto own = out;
    while (true) {
        if (whole(f)) return out;
        add(f);
        if (is_repo(f)) { whole(f.parent_path()); return out; }
        if (!f.has_relative_path()) return own;   // no telling where the project ends: somebody else's ARC.md isn't its
        f = f.parent_path();
    }
}

std::string find_paper(const std::string& root, const Paper& paper) {
    for (const auto& folder : paper_folders(root))
        if (const auto p = fs::path(folder) / paper.file; is_file(p)) return p.string();
    return {};
}

}  // namespace naomi::core
