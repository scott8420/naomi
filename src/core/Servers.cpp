#include "core/Servers.hpp"
#include "core/Git.hpp"
#include "core/Search.hpp"     // in_filter
#include "core/Workspace.hpp"  // all_files

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace naomi::core {

const std::vector<Server>& servers() {
    // clangd: the index is for uses and renaming, all over the project; no limits, or it
    // would leave some out without a word. The headers it has read stay in memory, or a
    // crash would leave them in /tmp.
    static const std::vector<Server> k = {
        {"clangd", "C and C++", {"c", "cpp", "chdr", "cpphdr", "objc"}, "clangd",
         {"--background-index", "--limit-references=0", "--rename-file-limit=0", "--pch-storage=memory", "--log=error"},
         "sudo dnf install clang-tools-extra", "sudo apt install clangd", "sudo pacman -S clang",
         "*.c, *.cc, *.cpp, *.cxx, *.c++, *.h, *.hh, *.hpp, *.hxx, *.h++, *.inl, *.ipp, *.tpp, *.ixx, *.cppm, *.m, *.mm",
         {".", "->", "::"}},
    };
    return k;
}

const Server* server_for(const std::string& language) {
    for (const auto& s : servers())
        if (std::find(s.languages.begin(), s.languages.end(), language) != s.languages.end()) return &s;
    return nullptr;
}

std::string flags_file(const std::string& path) {
    if (path.empty()) return {};
    std::error_code ec;
    for (fs::path f = fs::path(path).parent_path();; f = f.parent_path()) {
        for (const char* name : {"compile_commands.json", "build/compile_commands.json", "compile_flags.txt"})
            if (fs::is_regular_file(f / name, ec)) return (f / name).string();
        if (!f.has_relative_path()) return {};
    }
}

std::string project_root(const std::string& flags) {
    if (flags.empty()) return {};
    const auto folder = fs::path(flags).parent_path();
    return (folder.filename() == "build" && folder.has_parent_path() ? folder.parent_path() : folder).string();
}

std::string index_folder(const std::string& flags) {
    return fs::path(flags).filename() == "compile_commands.json" ? (fs::path(project_root(flags)) / ".cache" / "clangd").string() : "";
}

void hide_from_git(const std::string& folder) {
    std::error_code ec;
    if (folder.empty()) return;
    const auto ignore = fs::path(folder) / ".gitignore";
    if (fs::exists(fs::symlink_status(ignore, ec)) || git_top(fs::path(folder).parent_path().parent_path().string()).empty()) return;
    fs::create_directories(folder, ec);
    if (!ec) std::ofstream(ignore) << "# From Naomi: clangd keeps here what it knows about the project. It can be deleted.\n*\n";
}

bool written_since(const std::string& root, const std::string& files, fs::file_time_type when, const std::set<std::string>& but,
                   const std::function<bool()>& stop) {
    bool cut = false;
    for (const auto& name : all_files(root, false, cut, stop)) {
        if (stop && stop()) return false;
        if (!in_filter(files, name)) continue;
        const auto path = fs::path(root) / name;
        std::error_code ec;
        if (const auto t = fs::last_write_time(path, ec); !ec && t > when && !but.contains(path.string())) return true;
    }
    return false;
}

std::vector<std::string> guessed_command(const Server& s, const std::string& language, const std::string& path) {
    if (s.id != "clangd" || (language != "cpp" && language != "cpphdr")) return {};
    std::vector<std::string> c{"clang++", "-std=c++2b", "-Wall"};   // the name every clang since 14 knows C++23 by
    if (language == "cpphdr") c.push_back("-xc++-header");
    c.push_back(path);
    return c;
}

bool guess_failed(const std::vector<Fault>& faults) {
    return std::any_of(faults.begin(), faults.end(), [](const Fault& f) { return f.code == "pp_file_not_found"; });
}

std::optional<std::chrono::milliseconds> Falls::fell(Time now) {
    using namespace std::chrono_literals;
    std::erase_if(m_falls, [&](Time t) { return now - t > 5min; });
    m_falls.push_back(now);
    switch (m_falls.size()) {
        case 1: return 300ms;
        case 2: return 3s;
        case 3: return 15s;
        default: return std::nullopt;
    }
}

}  // namespace naomi::core
