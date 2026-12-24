#include "core/Servers.hpp"
#include "core/Git.hpp"
#include "core/Proc.hpp"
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
    // The others are the ones Kate starts.
    static const std::vector<Server> k = {
        {.id = "clangd", .title = "C and C++", .languages = {"c", "cpp", "chdr", "cpphdr", "objc"}, .program = "clangd",
         .args = {"--background-index", "--limit-references=0", "--rename-file-limit=0", "--pch-storage=memory", "--log=error"},
         .fedora = "sudo dnf install clang-tools-extra", .debian = "sudo apt install clangd", .arch = "sudo pacman -S clang",
         .files = "*.c, *.cc, *.cpp, *.cxx, *.c++, *.h, *.hh, *.hpp, *.hxx, *.h++, *.inl, *.ipp, *.tpp, *.ixx, *.cppm, *.m, *.mm",
         .leads = {".", "->", "::"}, .letters = {}, .needs = {}, .flags = true},
        {.id = "gopls", .title = "Go", .languages = {"go"}, .program = "gopls", .args = {},
         .fedora = "sudo dnf install gopls golang", .debian = "sudo apt install gopls golang-go", .arch = "sudo pacman -S gopls go",
         .files = "*.go, go.mod, go.sum, go.work", .leads = {"."}, .letters = {},
         .needs = {"go", "sudo dnf install golang", "sudo apt install golang-go", "sudo pacman -S go", {}}, .told = true},
        {.id = "bash", .title = "shell scripts", .languages = {"sh"}, .program = "bash-language-server", .args = {"start"},
         .fedora = "sudo dnf install nodejs-bash-language-server ShellCheck", .debian = "sudo apt install npm shellcheck && sudo npm install -g bash-language-server",
         .arch = "sudo pacman -S bash-language-server shellcheck",
         .files = "*.sh, *.bash, *.inc, *.command", .leads = {"$", "${"}, .letters = "-",
         .needs = {"shellcheck", "sudo dnf install ShellCheck", "sudo apt install shellcheck", "sudo pacman -S shellcheck", {}}},
        // It reads the disk anew for each question.
        {.id = "pylsp", .title = "Python", .languages = {"python", "python3"}, .program = "pylsp", .args = {},
         .fedora = "sudo dnf install python3-lsp-server python3-pyflakes", .debian = "sudo apt install python3-pylsp python3-pyflakes",
         .arch = "sudo pacman -S python-lsp-server python-pyflakes",
         .files = "*.py, *.pyi, *.pyw", .leads = {"."}, .letters = {},
         .needs = {"pyflakes", "sudo dnf install python3-pyflakes", "sudo apt install python3-pyflakes", "sudo pacman -S python-pyflakes",
                   {"pyflakes", "pylsp_ruff", "pylsp_mypy"}}, .remembers = false},
    };
    return k;
}

std::string known_languages() {
    std::vector<std::string> all;
    for (const auto& s : servers()) all.push_back(s.title);
    std::string out;
    for (std::size_t i = 0; i < all.size(); ++i) out += (i == 0 ? "" : i + 1 == all.size() ? " and " : ", ") + all[i];
    return out;
}

bool has_needs(const Server& s, const std::string& program, const std::function<bool()>& stop) {
    if (s.needs.program.empty()) return true;
    // A Python server finds only what its own Python does, which the first line of it names.
    std::string first;
    if (!s.needs.modules.empty()) std::getline(std::ifstream(program) >> std::ws, first);
    if (first.starts_with("#!")) first.erase(2, first.find_first_not_of(" \t", 2) - 2);   // Debian writes "#! /usr/bin/python3"
    if (first.starts_with("#!/") && first.find("python") != first.npos && first.find("/env ") == first.npos) {
        Command c;
        for (std::size_t at = 2; at < first.size();) {
            const auto end = std::min(first.find(' ', at), first.size());
            if (end > at) c.args.push_back(first.substr(at, end - at));
            at = end + 1;
        }
        // Looked for, not run.
        c.args.insert(c.args.end(), {"-c", "import sys, importlib.util as u; sys.exit(0 if any(u.find_spec(m) for m in sys.argv[1:]) else 9)"});
        c.args.insert(c.args.end(), s.needs.modules.begin(), s.needs.modules.end());
        c.folder = "/";
        c.timeout = std::chrono::seconds(10);
        if (const auto r = run(c, stop); r.ok() || (r.end == Ran::End::Exited && r.code == 9)) return r.ok();
    }
    return !find_program(s.needs.program).empty();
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

Written files_written(const std::string& root, const std::string& files, const std::function<bool()>& stop) {
    Written out;
    if (root.empty()) return out;
    bool cut = false;
    for (const auto& name : all_files(root, false, cut, stop)) {
        if (stop && stop()) break;
        if (!in_filter(files, name)) continue;
        const auto path = fs::path(root) / name;
        std::error_code ec;
        if (const auto t = fs::last_write_time(path, ec); !ec) out[path.string()] = t;
    }
    return out;
}

std::vector<Change> changes(const Written& before, const Written& now) {
    std::vector<Change> out;
    for (const auto& [path, t] : now) {
        const auto was = before.find(path);
        if (was == before.end()) out.push_back({path, Change::What::New});
        else if (was->second != t) out.push_back({path, Change::What::Written});
    }
    for (const auto& [path, t] : before) if (!now.contains(path)) out.push_back({path, Change::What::Gone});
    return out;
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
