#include "core/Servers.hpp"

#include <algorithm>
#include <filesystem>

namespace fs = std::filesystem;

namespace naomi::core {

const std::vector<Server>& servers() {
    // clangd: its index would be written into the project (.cache/clangd), and only
    // finding uses needs that. The headers it has read stay in memory, or a crash
    // would leave them in /tmp.
    static const std::vector<Server> k = {
        {"clangd", "C and C++", {"c", "cpp", "chdr", "cpphdr", "objc"}, "clangd",
         {"--background-index=false", "--pch-storage=memory", "--log=error"},
         "sudo dnf install clang-tools-extra", "sudo apt install clangd", "sudo pacman -S clang"},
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
