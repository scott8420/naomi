#include "core/Terminal.hpp"
#include "core/PaletteShelf.hpp"
#include "core/Shortcuts.hpp"
#include "selftest.hpp"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>
#include <string>
#include <thread>

#include <pty.h>
#include <sys/wait.h>
#include <unistd.h>

namespace core = naomi::core;
namespace fs = std::filesystem;

namespace {

bool soon(const std::function<bool()>& so) {
    for (int i = 0; i < 500; ++i) {
        if (so()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

// A shell with a terminal, as VTE gives it one.
struct Shell {
    int fd = -1;
    pid_t pid = -1;
    std::string heard;
    explicit Shell(const std::string& folder) {
        pid = ::forkpty(&fd, nullptr, nullptr, nullptr);
        if (pid == 0) {
            if (::chdir(folder.c_str()) != 0) ::_exit(9);
            ::setenv("PS1", "> ", 1);
            ::execlp("bash", "bash", "--norc", "--noprofile", "-i", static_cast<char*>(nullptr));
            ::_exit(9);
        }
    }
    ~Shell() {
        if (pid > 0) { ::kill(pid, SIGKILL); ::waitpid(pid, nullptr, 0); }
        if (fd >= 0) ::close(fd);
    }
    Shell(const Shell&) = delete;
    Shell& operator=(const Shell&) = delete;
    void type(const std::string& s) const { if (::write(fd, s.data(), s.size()) < 0) return; }
};

void test_keys() {
    const auto goes = [](const char* key, bool ctrl, bool shift = false, bool alt = false) { return core::terminal_first(key, {ctrl, shift, alt}); };
    check("terminal: the debugger's keys", core::is_debug_key("F5", {}) && core::is_debug_key("F11", {false, true, false}) && core::is_debug_key("F9", {true, false, false}) &&
                                          !core::is_debug_key("F9", {}) && !core::is_debug_key("c", {true, false, false}));
    check("keys: Ctrl+W, P, Z, S, C are the shell's", goes("w", true) && goes("p", true) && goes("z", true) && goes("s", true) && goes("c", true));
    check("keys: with caps lock too", goes("W", true));
    check("keys: Alt+anything is the shell's", goes("b", false, false, true) && goes("Down", false, true, true) && goes("p", true, false, true));
    check("keys: F1 to F12 are the shell's", goes("F1", false) && goes("F9", false) && goes("F10", false) && goes("F3", false, true));
    check("keys: plain typing needs no help", !goes("a", false) && !goes("F", false, true) && !goes("Return", false) && !goes("Escape", false));
    check("keys: Ctrl+Shift+letter is Naomi's", !goes("B", true, true) && !goes("f", true, true));
    check("keys: Ctrl+_ and Ctrl+@ are the shell's", goes("underscore", true, true) && goes("at", true, true) && goes("slash", true));
    check("keys: Ctrl+` comes back, zoom and tabs work",
          !goes("grave", true) && !goes("plus", true, true) && !goes("minus", true) && !goes("0", true) && !goes("Tab", true) && !goes("Page_Down", true));

    // What of Naomi's own works in there, all of it: a new shortcut must be put on one side.
    std::set<std::string> kept;
    for (const auto& s : core::shortcut_registry())
        for (const auto& a : s.accels) {
            const auto has = [&a](const char* m) { return a.find(m) != std::string::npos; };
            if (!core::terminal_first(a.substr(a.rfind('>') + 1), {has("<Ctrl>"), has("<Shift>"), has("<Alt>")})) kept.insert(s.action.substr(4));
        }
    const std::set<std::string> wanted = {"build", "show-build", "format", "save-as", "search", "search-replace", "open-folder", "new-project", "focus-tree", "shortcuts",
                                          "settings", "show-preview", "next-tab", "prev-tab", "reopen", "terminal", "zoom-in", "zoom-out", "zoom-reset", "language"};
    std::string odd;
    for (const auto& k : kept) if (!wanted.contains(k)) odd += " +" + k;
    for (const auto& k : wanted) if (!kept.contains(k)) odd += " -" + k;
    check("keys: exactly these of Naomi's work in the terminal", odd.empty(), odd);
}

void test_places(const fs::path& dir) {
    fs::create_directories(dir / "code");
    fs::create_directories(dir / "src");
    const std::string code = dir / "code", root = dir, file = dir / "src/a.cpp", home = "/tmp";
    check("starts: in the project's code", core::terminal_folder(code, root, file, home) == code);
    check("starts: or the open folder", core::terminal_folder("", root, file, home) == root);
    check("starts: or beside the file", core::terminal_folder("", "", file, home) == (dir / "src").string());
    check("starts: or at home", core::terminal_folder("", "", "", home) == home);
    check("starts: never in a folder that has gone", core::terminal_folder(dir / "gone", root, file, home) == root);

    std::ofstream(dir / "notes") << "x";
    check("shell: yours", core::users_shell("/bin/sh", "/bin/false") == "/bin/sh");
    check("shell: the system's, if $SHELL is not one", core::users_shell(dir / "gone", "/bin/bash") == "/bin/bash");
    check("shell: a file that can't be run isn't one, nor a bare name", core::users_shell(dir / "notes", "bash") == "/bin/sh");

    const char* env[] = {"HOME=/h", "TERM=dumb", "TERM_PROGRAM=x", "GNOME_TERMINAL_SCREEN=1", "COLUMNS=80", "EMPTY=", "A=b=c", nullptr};
    check("environment: ours, without the last terminal's", core::terminal_env(env) == std::vector<std::string>{"HOME=/h", "EMPTY=", "A=b=c"});
    check("environment: none is none", core::terminal_env(nullptr).empty());
}

void test_cd(const fs::path& dir) {
    check("cd: a control character is refused",
          !core::cd_line("/tmp/a\nrm -rf x") && !core::cd_line("/tmp/a\x03") && !core::cd_line("/tmp/\x1b[A") && !core::cd_line("/tmp/\x7f") && !core::cd_line(""));

    const fs::path odd = dir / "it's; touch BAD $(touch BAD) `touch BAD` \"é\" !!";
    fs::create_directories(odd);
    fs::create_directories(dir / "-n");
    Shell shell(dir);
    check("shell: where it is", soon([&] { return core::folder_of(shell.pid) == dir.string(); }), core::folder_of(shell.pid));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));   // readline up: before it, ^U is the tty's
    shell.type("touch HALF");                                      // typed, not entered
    shell.type(*core::cd_line(odd));
    check("cd: the oddest name is only a name", soon([&] { return core::folder_of(shell.pid) == odd.string(); }), core::folder_of(shell.pid));
    shell.type(*core::cd_line(dir / "-n"));
    check("cd: one that starts with a dash", soon([&] { return core::folder_of(shell.pid) == (dir / "-n").string(); }));
    int bad = 0;
    for (const auto& e : fs::recursive_directory_iterator(dir)) if (e.path().filename() == "BAD" || e.path().filename().string().starts_with("HALF")) ++bad;
    check("cd: nothing in the name was run, nor what was half typed", bad == 0);

    check("running: a waiting shell is nothing", soon([&] { return core::running_in(shell.fd, shell.pid).empty(); }));
    shell.type("sleep 60\n");
    check("running: by name", soon([&] { return core::running_in(shell.fd, shell.pid) == "sleep"; }), core::running_in(shell.fd, shell.pid));
    shell.type("\x03");
    check("running: and over again", soon([&] { return core::running_in(shell.fd, shell.pid).empty(); }));
    shell.type("sleep 61 &\n");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    check("running: not what is in the background", core::running_in(shell.fd, shell.pid).empty());
    check("running: no shell, no terminal", core::running_in(-1, 1).empty() && core::running_in(shell.fd, 0).empty() && core::folder_of(0).empty());
    shell.type("kill %1\n");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

void test_colours() {
    core::Palette base;
    for (const auto& item : core::shipped_palettes()) {
        std::ifstream in(std::string(NAOMI_SOURCE_DIR) + "/resources/palettes/" + item.id + ".css");
        std::stringstream css;
        css << in.rdbuf();
        core::Palette p;
        if (core::parse_palette(css.str(), base.colours.empty() ? nullptr : &base, p)) { check("colours/" + item.id, false); continue; }
        if (base.colours.empty()) base = p;
        const auto c = core::terminal_colours(p);
        double least = 21;
        int which = 0;
        // Not "black", which is the ground's side on a dark palette. Every other can be text.
        for (std::size_t i = p.light() ? 0 : 1; i < c.size(); ++i)
            if (const double now = core::contrast(c[i], p.at("code_ground")); now < least) { least = now; which = static_cast<int>(i); }
        std::ostringstream said;
        said << which << " is " << least;
        check("colours/" + item.id + ": sixteen, and each can be read", c.size() == 16 && least >= 3.0, said.str());
        check("colours/" + item.id + ": black is dark", core::contrast(c[0], "#ffffff") > 4.5);
    }
}

}  // namespace

void test_terminal() {
    const fs::path dir = fs::canonical(fs::temp_directory_path()) / ("naomi-terminal-" + std::to_string(::getpid()));
    fs::create_directories(dir);
    test_keys();
    test_places(dir);
    test_cd(dir);
    test_colours();
    fs::remove_all(dir);
}
