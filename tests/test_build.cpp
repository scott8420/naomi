#include "core/BuildLog.hpp"
#include "core/Proc.hpp"
#include "core/Project.hpp"
#include "core/Workspace.hpp"
#include "selftest.hpp"

#include <chrono>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

// The build panel's rules: which scripts a folder has, output as it comes and a
// stop that leaves nothing half-made, and which lines are errors in which file.

namespace core = naomi::core;
namespace fs = std::filesystem;
using namespace std::chrono_literals;
using core::Severity;

namespace {

void spill(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}
void script(const fs::path& p, const std::string& body) {
    spill(p, "#!/bin/sh\n" + body + "\n");
    ::chmod(p.c_str(), 0755);
}
std::string slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

void test_layout(const fs::path& root) {
    const auto space = root / "naomi-project", repo = space / "naomi";
    for (const char* d : {"aaa", "backups/old", "docs", "scripts", "naomi/src/docs", "naomi/.git"}) fs::create_directories(space / d);
    const auto at = [](const fs::path& p) { return p.string(); };
    const auto paper = [&](const fs::path& from, std::size_t i = 0) { return core::find_paper(from.string(), core::papers()[i]); };

    auto l = core::find_layout(at(space));
    check("layout: a NAME-project and its parts", l && l.name == "naomi" && l.code == at(repo) && l.docs == at(space / "docs") &&
          l.scripts == at(space / "scripts") && l.backups == at(space / "backups"));
    check("layout: each part is what it is", l.part(at(repo)) == core::Part::Code && l.part(at(space / "docs")) == core::Part::Docs &&
          l.part(at(space / "aaa")) == core::Part::None && l.part("") == core::Part::None);
    check("layout: the code by itself is no such folder", !core::find_layout(at(repo)) && !core::find_layout("") && !core::find_layout("/"));

    core::FolderTree t;
    t.open(at(space));
    std::string names;
    for (const auto& r : t.rows()) names += r.name + " ";
    check("layout: the tree puts the code first, the rest after", names == "naomi docs scripts backups aaa ", names);
    std::string why;
    t.expand(at(repo), why);
    t.expand(at(repo / "src"), why);
    const int deep = t.find(at(repo / "src/docs"));
    check("layout: a docs/ further down is only a folder", deep > 0 && t.rows()[static_cast<std::size_t>(deep)].part == core::Part::None);
    fs::rename(repo, space / "Naomi");
    check("layout: Naomi will do for naomi", core::find_layout(at(space)).code == at(space / "Naomi"));
    fs::rename(space / "Naomi", space / "editor");
    fs::create_directories(space / "docs/.git");
    check("layout: or the only repository there, which the docs' own isn't", core::find_layout(at(space)).code == at(space / "editor"));
    fs::create_directories(space / "other/.git");
    check("layout: of two, neither", !core::find_layout(at(space)));
    t.refresh();
    check("layout: the tree follows", !t.layout() && t.rows().front().name == "aaa" && t.rows().front().part == core::Part::None);
    fs::remove_all(space / "other");
    fs::remove_all(space / "docs/.git");
    fs::rename(space / "editor", repo);
    fs::create_directories(space / ".git");
    check("layout: a repository called NAME-project is a repository", !core::find_layout(at(space)));
    fs::remove(space / ".git");

    check("papers: none yet", paper(space).empty() && paper(repo).empty() && core::find_paper("", core::papers()[0]).empty());
    spill(root / "HANDOFF.md", "somebody else's");
    spill(space / "docs/HANDOFF.md", "x");
    spill(space / "docs/RULES.md", "x");
    const auto handoff = at(space / "docs/HANDOFF.md");
    check("papers: from the project's folder", paper(space) == handoff && paper(space, 1) == at(space / "docs/RULES.md") && paper(space, 2).empty());
    check("papers: from the repository in it", paper(repo) == handoff);
    check("papers: from deep in that, and from the docs", paper(repo / "src/docs") == handoff && paper(space / "docs") == handoff);
    fs::remove(repo / ".git");
    check("papers: from code that is no repository yet", paper(repo / "src") == handoff);
    fs::create_directories(repo / ".git");
    spill(repo / "docs/HANDOFF.md", "x");
    check("papers: the nearest one wins", paper(repo) == at(repo / "docs/HANDOFF.md") && paper(space) == handoff);
    fs::create_directories(space / "docs/ARC.md");
    check("papers: a folder of that name is not one", paper(space, 2).empty());

    const auto lone = root / "lone";
    fs::create_directories(lone / "src");
    fs::create_directories(lone / ".git");
    check("papers: never from outside the repository", paper(lone).empty() && paper(lone / "src").empty());
    spill(lone / "ARC.md", "x");
    check("papers: beside the code, in any repository", paper(lone / "src", 2) == at(lone / "ARC.md"));
    fs::create_directories(root / "loose/notes");
    spill(root / "loose/ARC.md", "x");
    check("papers: nor above a folder that is no project", paper(root / "loose/notes", 2).empty() && paper(root / "loose", 2) == at(root / "loose/ARC.md"));
}

void test_project(const fs::path& root) {
    const auto repo = root / "demo-project" / "demo";
    script(repo / "build.sh", "true");
    script(repo / "install.sh", "[ \"$1\" = --release ]");
    spill(repo / "CMakeLists.txt", "# add_executable(old_selftest x.cpp)\nadd_executable(demo main.cpp)\nadd_executable(\n  demo_selftest t.cpp)\n");
    fs::create_directories(repo / ".git");
    fs::create_directories(repo / "src/deep");
    fs::create_directories(root / "demo-project/docs");

    auto p = core::find_project(repo.string());
    check("project: build, selftest and install", p.build && p.selftest && p.install && p.folder == repo.string());
    if (!p.build || !p.selftest || !p.install) return;
    check("project: a script is named as you'd type it, and run by its whole path",
          p.build->shown == "./build.sh" && p.build->args == std::vector{(repo / "build.sh").string()} && p.build->missing.empty());
    check("project: the selftest is known before it is built, and says so", p.selftest->shown == "./build/demo_selftest" && !p.selftest->missing.empty(), p.selftest->shown);
    script(repo / "build/demo_selftest", "true");
    check("project: and can run once it is", core::find_project(repo.string()).selftest->missing.empty());
    check("project: build and install read the files, the selftest doesn't", p.build->reads_files && p.install->reads_files && !p.selftest->reads_files);
    check("project: --release, if install.sh knows it", p.has_release && core::released(*p.install).args.back() == "--release" &&
                                                            core::released(*p.install).shown == "./install.sh --release");
    script(repo / "install.sh", "true");
    check("project: and not if it doesn't", !core::find_project(repo.string()).has_release);

    check("project: found from the workspace around it", core::find_project((root / "demo-project").string()).folder == repo.string());
    check("project: found from a folder inside it", core::find_project((repo / "src/deep").string()).folder == repo.string());
    script(root / "build.sh", "true");
    check("project: never from outside the repository", !core::find_project((root / "demo-project/docs").string()).any());
    fs::remove(repo / "build.sh");
    check("project: nor past the top of it", core::find_project((repo / "src").string()).folder == repo.string() && !core::find_project((repo / "src").string()).build);
    spill(repo / "build.sh", "#!/bin/sh\n");
    p = core::find_project(repo.string());
    check("project: a script not allowed to run says what to do", p.build && p.build->missing.find("chmod +x") != std::string::npos);
    check("project: no folder, no project", !core::find_project("").any() && !core::find_project((root / "nowhere").string()).any());

    const auto plain = root / "plain";
    spill(plain / "CMakeLists.txt", "add_executable(${PROJECT_NAME}_selftest t.cpp)\n");
    check("project: a name CMake puts together isn't guessed at", !core::find_project(plain.string()).any());
    script(plain / "build/x_selftest", "true");
    const auto built = core::find_project(plain.string());
    check("project: but is found once built", built.selftest && built.selftest->shown == "./build/x_selftest");
}

void test_live(const fs::path& root) {
    std::string heard;
    std::vector<std::chrono::steady_clock::time_point> when;
    core::Command c{{"sh", "-c", "echo one; echo two >&2; sleep 0.3; echo three; exit 4"}};
    c.on_output = [&](std::string_view s) { heard += s; when.push_back(std::chrono::steady_clock::now()); };
    c.timeout = 0ms;
    c.max_output = 1;
    auto r = core::run(c);
    check("live: both outputs, in the order they were written", heard == "one\ntwo\nthree\n" && r.out.empty() && r.err.empty(), heard);
    check("live: as they come", when.size() >= 2 && when.back() - when.front() > 150ms);
    check("live: the exit code", r.end == core::Ran::End::Exited && r.code == 4);

    c.args = {"sh", "-c", "if (: </dev/tty) 2>/dev/null; then echo tty; else echo none; fi"};
    heard.clear();
    r = core::run(c);
    check("live: no terminal to ask for a password on", heard == "none\n", heard);

    // What a make does: told to end, it takes away what it was half-way through.
    const auto half = root / "half.o";
    c.args = {"sh", "-c", "(trap 'sleep 0.2; rm -f \"$1\"; echo tidied; exit 1' TERM; echo x >\"$1\"; echo ready; while :; do sleep 0.02; done) & wait", "sh", half.string()};
    c.grace = 5000ms;
    heard.clear();
    auto t = std::chrono::steady_clock::now();
    r = core::run(c, [&] { return heard.find("ready") != std::string::npos; });
    auto took = std::chrono::steady_clock::now() - t;
    check("stop: it may tidy up first, though what started it has gone", r.end == core::Ran::End::Stopped && !fs::exists(half) && heard.find("tidied") != std::string::npos, heard);
    check("stop: and isn't waited for longer than it takes", took < 4s);
    c.args = {"sh", "-c", "trap '' TERM; echo ready; while :; do sleep 0.02; done"};
    c.grace = 200ms;
    heard.clear();
    t = std::chrono::steady_clock::now();
    r = core::run(c, [&] { return heard.find("ready") != std::string::npos; });
    took = std::chrono::steady_clock::now() - t;
    check("stop: one that won't is killed", r.end == core::Ran::End::Stopped && took >= 200ms && took < 3s);
}

std::string told(const core::BuildLog& log, const fs::path& root) {   // "E src/a.cpp:3:7 message|"
    std::string out;
    for (const auto& p : log.problems()) {
        out += p.severity == Severity::Error ? "E " : p.severity == Severity::Warning ? "W " : "N ";
        if (!p.place.path.empty())
            out += (p.place.path.starts_with(root.string() + "/") ? p.place.path.substr(root.string().size() + 1) : p.place.path) + ":" +
                   std::to_string(p.place.line) + ":" + std::to_string(p.place.column) + " ";
        out += p.message + "|";
    }
    return out;
}

void test_log(const fs::path& root) {
    for (const char* f : {"src/a.cpp", "src/b.hpp", "src/with space.cpp", "CMakeLists.txt", "build.sh", "sub/c.cpp"}) spill(root / f, "x\n");
    const auto r = root.string();
    const auto says = [&](const std::string& name, const std::string& text, const std::string& want) {
        core::BuildLog log(r);
        log.feed(text);
        log.finish();
        const auto got = told(log, root);
        check("log: " + name, got == want, got == want ? "" : got);
    };
    says("GCC, with a whole path", r + "/src/a.cpp:3:7: error: 'x' was not declared in this scope\n    3 |  x;\n      |  ^\n", "E src/a.cpp:3:7 'x' was not declared in this scope|");
    says("a warning keeps its switch", "src/a.cpp:3:7: warning: unused variable 'x' [-Wunused-variable]\n", "W src/a.cpp:3:7 unused variable 'x' [-Wunused-variable]|");
    says("no column; fatal; internal", "src/a.cpp:3: error: one\nsrc/a.cpp:4:1: fatal error: two\nsrc/a.cpp:5:1: internal compiler error: three\n",
         "E src/a.cpp:3:0 one|E src/a.cpp:4:1 two|E src/a.cpp:5:1 three|");
    says("a space in the name", "src/with space.cpp:1:2: error: m\n", "E src/with space.cpp:1:2 m|");
    says("ninja names files from build/", "../src/a.cpp:3:7: error: m\n", "E src/a.cpp:3:7 m|");
    says("the same warning from every file that includes it, once, with its notes",
         "src/b.hpp:1:1: warning: w\nsrc/a.cpp:2:2: note: n\nsrc/b.hpp:1:1: warning: w\nsrc/a.cpp:2:2: note: n\n", "W src/b.hpp:1:1 w|N src/a.cpp:2:2 n|");
    says("a note that explains two errors is under both", "src/a.cpp:1:1: error: a\nsrc/b.hpp:9:9: note: n\nsrc/a.cpp:2:1: error: b\nsrc/b.hpp:9:9: note: n\n",
         "E src/a.cpp:1:1 a|N src/b.hpp:9:9 n|E src/a.cpp:2:1 b|N src/b.hpp:9:9 n|");
    says("a file that isn't there has no place to go to", "nowhere.cpp:3:7: error: m\n", "E m|");
    says("make goes into a folder and out again",
         "make[1]: Entering directory '" + r + "/sub'\nc.cpp:1:1: error: m\nmake[1]: Leaving directory '" + r + "/sub'\n", "E sub/c.cpp:1:1 m|");
    says("the linker, with a line", "/usr/bin/ld: src/a.cpp:12: undefined reference to `gone()'\ncollect2: error: ld returned 1 exit status\n", "E src/a.cpp:12:0 undefined reference to `gone()'|");
    says("the linker, with a section too", "/usr/bin/ld: x.o: in function `f()':\n" + r + "/src/a.cpp:5:(.text+0x1f): undefined reference to `gone()'\n", "E src/a.cpp:5:0 undefined reference to `gone()'|");
    says("the linker, with no line", "/usr/bin/ld: x.o: in function `f()':\na.cpp:(.text+0x1f): undefined reference to `gone()'\n", "E undefined reference to `gone()'|");
    says("a library that isn't there", "/usr/bin/ld: cannot find -lnope: No such file or directory\n", "E cannot find -lnope: No such file or directory|");
    says("CMake: the words are on the lines below",
         "-- ok\nCMake Error at CMakeLists.txt:3 (find_package):\n  By not providing \"FindNope.cmake\" this\n  project has asked.\n\n  Could not find it.\n\n\n-- Configuring incomplete\n",
         "E CMakeLists.txt:3:0 By not providing \"FindNope.cmake\" this project has asked.|");
    says("CMake: a warning, and one with no file", "CMake Warning (dev) at CMakeLists.txt:9 (x):\n  Policy.\nCMake Error: No source.\n", "W CMakeLists.txt:9:0 Policy.|E No source.|");
    says("a shell script", "./build.sh: line 12: foo: command not found\n", "E build.sh:12:0 foo: command not found|");
    says("words that only look like one", "in all: line 12: is long\nmake: *** [Makefile:91: all] Error 2\n[ 50%] Building error: no\n10:30: ready\n", "");
    says("an assert", "demo: " + r + "/src/a.cpp:7: void f(): Assertion `n > 0' failed.\n", "E src/a.cpp:7:0 Assertion `n > 0' failed.|");
    says("the sanitizer", "src/a.cpp:7:3: runtime error: division by zero\n", "E src/a.cpp:7:3 division by zero|");
    says("a selftest", "  PASS  one: error: said\n  FAIL  two  (got 3)\n5 pass / 1 fail\n", "E two  (got 3)|");
    says("the compiler killed for want of memory", "c++: fatal error: Killed signal terminated program cc1plus\n", "E Killed signal terminated program cc1plus|");
    says("absurd numbers lead nowhere", "src/a.cpp:99999999999999999999:1: error: m\nsrc/a.cpp:0:1: error: m\n:3:1: error: m\n", "E m|");

    core::BuildLog log(r);
    std::vector<std::string> lines;
    const std::string text = "\x1b[1msrc/a.cpp:3:7:\x1b[0m \x1b[31;1merror: \x1b[0mm\r\n10%\r20%\r30%\n[ 45%] Building\n\x1b]8;;http://x\x1b\\link\x1b]8;;\a\nend";
    for (const char c : text) for (auto& l : log.feed(std::string(1, c))) lines.push_back(l);   // cut everywhere
    for (auto& l : log.finish()) lines.push_back(l);
    check("log: colours, progress bars and links come out plain, wherever it is cut",
          lines == std::vector<std::string>{"src/a.cpp:3:7: error: m", "30%", "[ 45%] Building", "link", "end"});
    check("log: and the error is seen", told(log, root) == "E src/a.cpp:3:7 m|");
    check("log: how far it is", log.progress() == "45%", log.progress());
    core::BuildLog endless(r);
    const std::string chunk(100'000, 'x');
    for (int i = 0; i < 200; ++i) endless.feed(chunk);
    const auto last = endless.finish();
    check("log: a line that never ends is cut", last.size() == 1 && last[0].size() < 5000);
    core::BuildLog many(r);
    for (int i = 1; i < 20'000; ++i) many.feed("src/a.cpp:" + std::to_string(i) + ":1: error: m\n");
    check("log: a flood of errors is not kept whole", many.problems().size() == 5000);
    check("log: which line of the output", [&] { core::BuildLog l(r); l.feed("a\nb\nsrc/a.cpp:1:1: error: m\n"); return l.problems().at(0).at == 2; }());

    const auto at = [&](const std::string& s) { const auto p = log.place_in(s); return p ? fs::path(p->path).filename().string() + ":" + std::to_string(p->line) : "-"; };
    check("log: a place anywhere in a line", at("In file included from src/a.cpp:3:") == "a.cpp:3" && at("                 from " + r + "/src/b.hpp:4,") == "b.hpp:4" &&
                                                at("src/with space.cpp:9:1: note: x") == "with space.cpp:9" && at("no such.cpp:3") == "-" && at("") == "-");
}

void test_verdict() {
    core::BuildLog none, some;
    some.feed("a:1: error: x\nb:1: error: y\nc:1: warning: z\n");
    core::Ran ok{core::Ran::End::Exited, 0, "", "", ""}, bad = ok, stopped = ok;
    bad.code = 2;
    stopped.end = core::Ran::End::Stopped;
    check("verdict: well", core::verdict("Build", ok, none, 12300ms) == "Build succeeded in 12 s", core::verdict("Build", ok, none, 12300ms));
    check("verdict: badly, and how many", core::verdict("Build", bad, some, 75s) == "Build failed in 1 min 15 s   ·   2 errors, 1 warning", core::verdict("Build", bad, some, 75s));
    check("verdict: badly, with nothing listed", core::verdict("Build", bad, none, 0s).find("code 2") != std::string::npos);
    check("verdict: stopped is not failed", core::verdict("Build", stopped, none, 5s) == "Build was stopped");
}

void test_place_now() {
    const auto at = [](const std::string& was, const std::string& now, int line, int column) {
        const auto [l, c] = core::place_now(was, now, {"", line, column});
        return std::to_string(l) + ":" + std::to_string(c);
    };
    const std::string text = "one\n\tint é = 1; zork;\nthree\n";
    check("place: a tab goes to the next 8, as GCC counts", at(text, text, 2, 20) == "2:13", at(text, text, 2, 20));
    check("place: past the end of the line, and of the file", at(text, text, 1, 99) == "1:4" && at(text, text, 99, 1) == "4:1", at(text, text, 1, 99) + " " + at(text, text, 99, 1));
    check("place: lines added above move it", at(text, "zero\n#include <x>\n" + text, 2, 20) == "4:13");
    check("place: a line added right above, too", at("a\nb\nc\n", "a\nnew\nb\nc\n", 2, 0) == "3:1" && at("a\nb\nc\n", "a\nnew\nb\nc\n", 2, 1) == "3:1", at("a\nb\nc\n", "a\nnew\nb\nc\n", 2, 0));
    check("place: lines taken away above move it", at("a\nb\nc\nd\n", "c\nd\n", 4, 1) == "2:1");
    check("place: an edit below doesn't", at("a\nb\nc\n", "a\nb\nc\nmore\n", 2, 1) == "2:1");
    check("place: into an empty text", at("a\nb\n", "", 2, 1) == "1:1" && at("", "", 5, 5) == "1:1");
}

}  // namespace

void test_build() {
    const auto root = fs::canonical(fs::temp_directory_path()) / ("naomi-build-" + std::to_string(::getpid()));
    fs::remove_all(root);
    fs::create_directories(root);
    test_layout(root / "y");
    test_project(root / "p");
    test_live(root);
    test_log(root / "l");
    test_verdict();
    test_place_now();

    // The real thing, if there is a compiler: the words and columns are its own.
    if (const auto cxx = core::find_program("c++"); cxx.empty()) skip("log: a real compiler", "no c++ here");
    else {
        spill(root / "r/real.cpp", "int f() {\n\tint é = 1; zork;\n\treturn é;\n}\n");
        core::BuildLog log((root / "r").string());
        core::Command c{{cxx, "-fsyntax-only", "-Wall", "real.cpp"}, (root / "r").string()};
        c.env = {{"LANGUAGE", "en"}};
        c.on_output = [&](std::string_view s) { log.feed(s); };
        const auto r = core::run(c);
        const auto text = slurp(root / "r/real.cpp");
        const bool one = log.problems().size() == 1;
        const auto [line, column] = one ? core::place_now(text, text, log.problems()[0].place) : std::pair{0, 0};
        check("log: a real compiler's error, to the letter", r.code != 0 && one && line == 2 && column == 13, told(log, root) + std::to_string(column));
    }
    fs::remove_all(root);
}
