#include "core/Terminal.hpp"
#include "core/Shortcuts.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string_view>

#include <unistd.h>

namespace fs = std::filesystem;

namespace naomi::core {

namespace {
// With Ctrl, and Naomi's all the same.
constexpr std::string_view kKept[] = {
    "grave", "dead_grave",                                               // this panel
    "Tab", "ISO_Left_Tab", "Page_Up", "Page_Down",                       // the tabs
    "plus", "equal", "minus", "0", "KP_Add", "KP_Subtract", "KP_0",      // zoom
    "comma", "question",                                                 // settings, the list of keys
};
// Said by the terminal, or the launcher, that Naomi was started from.
constexpr std::string_view kNotOurs[] = {
    "COLUMNS", "LINES", "WINDOWID", "TERMCAP", "DESKTOP_STARTUP_ID", "XDG_ACTIVATION_TOKEN", "INSIDE_EMACS",
    "TERM", "COLORTERM", "VTE_VERSION", "TERM_PROGRAM", "TERM_PROGRAM_VERSION",
    "GIO_LAUNCHED_DESKTOP_FILE", "GIO_LAUNCHED_DESKTOP_FILE_PID", "TMUX", "TMUX_PANE", "STY",
};
constexpr std::string_view kNotOursEither[] = {"GNOME_TERMINAL_", "KONSOLE_", "PTYXIS_", "KITTY_", "VSCODE_"};
}  // namespace

std::string users_shell(const std::string& from_env, const std::string& from_system) {
    for (const auto& s : {from_env, from_system}) {
        std::error_code ec;
        if (fs::path(s).is_absolute() && fs::is_regular_file(s, ec) && ::access(s.c_str(), X_OK) == 0) return s;
    }
    return "/bin/sh";
}

std::string terminal_folder(const std::string& code, const std::string& root, const std::string& file, const std::string& home) {
    for (const auto& f : {code, root, file.empty() ? "" : fs::path(file).parent_path().string(), home}) {
        std::error_code ec;
        if (!f.empty() && fs::is_directory(f, ec)) return f;
    }
    return "/";
}

std::vector<std::string> terminal_env(const char* const* env) {
    std::vector<std::string> out;
    for (; env && *env; ++env) {
        const std::string_view line = *env;
        const auto name = line.substr(0, line.find('='));
        if (std::ranges::find(kNotOurs, name) != std::end(kNotOurs)) continue;
        if (std::ranges::any_of(kNotOursEither, [&](auto start) { return name.starts_with(start); })) continue;
        out.emplace_back(line);
    }
    return out;
}

bool terminal_first(const std::string& key, Held held) {
    if (held.alt) return true;
    if (!held.ctrl) return key.size() > 1 && key[0] == 'F' && std::isdigit(static_cast<unsigned char>(key[1]));   // F1 to F12
    if (std::ranges::find(kKept, key) != std::end(kKept)) return false;
    return !(held.shift && key.size() == 1 && std::isalpha(static_cast<unsigned char>(key[0])));
}

bool is_debug_key(const std::string& key, Held held) {
    const std::string typed = std::string(held.ctrl ? "<Ctrl>" : "") + (held.shift ? "<Shift>" : "") + (held.alt ? "<Alt>" : "") + key;
    return std::ranges::any_of(shortcut_registry(), [&](const ShortcutSpec& s) {
        return s.section == "Debug" && std::ranges::find(s.accels, typed) != s.accels.end();
    });
}

std::optional<std::string> cd_line(const std::string& folder) {
    if (folder.empty()) return std::nullopt;
    std::string quoted = "'";
    for (const char c : folder) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7f) return std::nullopt;
        if (c == '\'') quoted += "'\\''";
        else quoted += c;
    }
    // To the end of what is half typed, and take it away. The space keeps it out of
    // the history, where the shell does that.
    return "\x05\x15 cd -- " + quoted + "'\n";
}

std::string running_in(int fd, pid_t pid) {
    const pid_t front = fd < 0 || pid <= 0 ? -1 : ::tcgetpgrp(fd);
    if (front <= 0 || front == pid) return {};
    std::ifstream in("/proc/" + std::to_string(front) + "/comm");
    std::string name;
    std::getline(in, name);
    return name.empty() ? "A program" : name;
}

std::string folder_of(pid_t pid) {
    std::error_code ec;
    if (pid <= 0) return {};
    const auto there = fs::read_symlink("/proc/" + std::to_string(pid) + "/cwd", ec);
    return ec || !fs::is_directory(there, ec) ? "" : there.string();
}

std::vector<std::string> terminal_colours(const Palette& p) {
    // 0 and 7 are "black" and "white": the ground's side and the text's on a dark
    // palette, and the other way about on a light one, so a program's black is dark.
    const bool light = p.light();
    const std::string dark = p.at(light ? "code_text" : "code_line"), pale = p.at(light ? "code_dim" : "code_text");
    std::vector<std::string> out{dark, p.at("code_bad"), p.at("code_good"), p.at("code_string"),
                                 p.at("code_name"), p.at("code_keyword"), p.at("code_type"), pale};
    const auto dim = p.at("code_comment");
    const std::vector<std::string> bright{dim, out[1], out[2], p.at("code_number"), out[4], out[5], out[6], p.at("code_text")};
    out.insert(out.end(), bright.begin(), bright.end());
    return out;
}

}  // namespace naomi::core
