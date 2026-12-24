#include "core/Diff.hpp"
#include "core/Formatters.hpp"
#include "core/Proc.hpp"
#include "core/TextFile.hpp"
#include "selftest.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

// Formatting: the door programs are run through, small edits and the caret, and
// above all that a tool's answer is only taken when it can be trusted. Most of
// it uses stand-in tools; the real ones are tried where they are installed.

namespace core = naomi::core;
namespace fs = std::filesystem;
using namespace std::chrono_literals;
using End = core::Formatted::End;

namespace {

void spill(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }
void script(const fs::path& p, const std::string& body) {
    spill(p, "#!/bin/sh\n" + body + "\n");
    ::chmod(p.c_str(), 0755);
}

struct Env {   // one variable, put back afterwards
    std::string name, was;
    bool had;
    Env(const std::string& n, const std::string& v) : name(n), had(std::getenv(n.c_str())) {
        if (had) was = std::getenv(n.c_str());
        ::setenv(n.c_str(), v.c_str(), 1);
    }
    ~Env() { if (had) ::setenv(name.c_str(), was.c_str(), 1); else ::unsetenv(name.c_str()); }
};

const core::Formatter& by_id(const std::string& id) {
    for (const auto& f : core::formatters()) if (f.id == id) return f;
    return core::formatters().back();
}

core::FormatJob job(const std::string& id, const std::string& path, const std::string& text) {
    const auto& f = by_id(id);
    return {&f, path, f.languages.empty() ? "" : f.languages.front(), text};
}

std::string result(const core::FormatJob& j, const core::Formatted& r) {
    std::string out;
    return core::apply_edits(j.text, r.edits, out) ? out : "(edits that don't fit)";
}

void test_proc(const fs::path& root) {
    auto r = core::run({{"cat"}, "", "text in\n"});
    check("proc: text in, text out", r.ok() && r.out == "text in\n" && r.err.empty(), r.why);
    r = core::run({{"printf", "%s|", "a; touch " + (root / "oops").string(), "$HOME", "`id`", "two words", "*"}});
    check("proc: arguments are never a shell's", r.out == "a; touch " + (root / "oops").string() + "|$HOME|`id`|two words|*|" && !fs::exists(root / "oops"), r.out);
    r = core::run({{"sh", "-c", "echo out; echo err >&2; exit 3"}});
    check("proc: both outputs and the exit code", !r.ok() && r.end == core::Ran::End::Exited && r.code == 3 && r.out == "out\n" && r.err == "err\n");
    r = core::run({{"sh", "-c", "pwd; echo $NAOMI_TEST"}, root.string(), "", {{"NAOMI_TEST", "yes"}}});
    check("proc: its folder and its environment", r.out == fs::canonical(root).string() + "\nyes\n", r.out);
    r = core::run({{"no-such-program-here"}});
    check("proc: one that isn't there says so", r.end == core::Ran::End::NotStarted && !r.why.empty(), r.why);
    r = core::run({{}});
    check("proc: nothing to run", r.end == core::Ran::End::NotStarted);

    const std::string big(20'000'000, 'x');
    r = core::run({{"cat"}, "", big});
    check("proc: 20 MB both ways", r.ok() && r.out == big);
    r = core::run({{"true"}, "", big});
    check("proc: one that never reads is no trouble", r.ok(), r.why);

    const auto timed = [](auto f) {
        const auto t = std::chrono::steady_clock::now();
        f();
        return std::chrono::steady_clock::now() - t;
    };
    const auto pid_file = (root / "pid").string();
    auto t = timed([&] { r = core::run({{"sh", "-c", "sleep 30 & echo $! > " + pid_file + "; wait"}, "", "", {}, 300ms}); });
    check("proc: out of time", r.end == core::Ran::End::TimedOut && t < 5s && !r.why.empty(), r.why);
    int pid = 0;
    std::ifstream(pid_file) >> pid;
    bool dead = false;   // a zombie nobody has collected yet counts as dead
    for (int i = 0; i < 100 && !dead; ++i) {
        std::string stat;
        std::getline(std::ifstream("/proc/" + std::to_string(pid) + "/stat"), stat);
        dead = stat.empty() || stat.find(") Z") != std::string::npos;
        if (!dead) std::this_thread::sleep_for(20ms);
    }
    check("proc: and what it started went with it", pid > 0 && dead);
    const auto from = std::chrono::steady_clock::now();
    t = timed([&] { r = core::run({{"sleep", "30"}}, [&] { return std::chrono::steady_clock::now() - from > 100ms; }); });
    check("proc: stopped when asked", r.end == core::Ran::End::Stopped && t < 5s);
    t = timed([&] { r = core::run({{"sh", "-c", "sleep 3 & echo done"}}); });
    check("proc: something left running isn't waited for", r.ok() && r.out == "done\n" && t < 2s);
    core::Command loud{{"yes"}};
    loud.max_output = 1'000'000;
    r = core::run(loud);
    check("proc: one that never stops talking is stopped", r.end == core::Ran::End::TooMuch, r.why);
    r = core::run({{"sh", "-c", "kill -SEGV $$"}});
    check("proc: a crash is not an answer", r.end == core::Ran::End::Killed && !r.why.empty(), r.why);
}

void test_diff() {
    const auto ok = [](const std::string& a, const std::string& b) {
        std::string out;
        return core::apply_edits(a, core::edits_between(a, b), out) && out == b;
    };
    check("diff: the same is nothing", core::edits_between("a\nb\n", "a\nb\n").empty());
    {
        const std::string a = "a  b\nc\n d", b = "a b\nc\n  d\n";
        const auto many = core::edits_between(a, b), single = core::one_edit(a, many);
        std::string out;
        check("diff: many as one", many.size() > 1 && single.size() == 1 && core::apply_edits(a, single, out) && out == b);
    }
    check("diff: from and to nothing", ok("", "abc\n") && ok("abc\n", "") && ok("", ""));
    const auto one = core::edits_between("int a;\n  int  b;\nint c;\n", "int a;\n    int b;\nint c;\n");
    check("diff: only the spacing is edited", std::all_of(one.begin(), one.end(), [](const auto& e) {
        return (e.was + e.now).find_first_not_of(" ") == std::string::npos; }) && one.size() == 2);
    check("diff: a word in the middle", core::edits_between("a = 'x'\nb\n", "a = \"x\"\nb\n") == std::vector<core::Edit>{{4, "'", "\""}, {6, "'", "\""}});
    check("diff: never half a character", [&] {
        for (const auto& e : core::edits_between("«é»\n", "«è»\n")) if (!core::valid_utf8(e.was) || !core::valid_utf8(e.now)) return false;
        return ok("«é»\n", "«è»\n");
    }());

    // Any two texts at all: the edits make one of the other.
    std::mt19937 rng(5);
    const std::vector<std::string> bits = {"a", "b", " ", "  ", "\n", "\n", "\t", "(", ")", "é", "日", "foo", ";"};
    const auto some = [&](int most) {
        std::string s;
        for (int n = std::uniform_int_distribution(0, most)(rng); n > 0; --n) s += bits[rng() % bits.size()];
        return s;
    };
    int bad = 0, halves = 0;
    for (int i = 0; i < 20000; ++i) {
        const std::string a = some(40);
        std::string b = i % 2 ? some(40) : a;
        if (i % 2 == 0)
            for (int k = 0; k < 3; ++k) {
                std::size_t at = b.empty() ? 0 : rng() % b.size();
                while (at < b.size() && (static_cast<unsigned char>(b[at]) & 0xC0) == 0x80) ++at;
                b.insert(at, bits[rng() % bits.size()]);
            }
        bad += !ok(a, b);
        for (const auto& e : core::edits_between(a, b)) halves += !core::valid_utf8(e.was) || !core::valid_utf8(e.now);
    }
    check("diff: 20,000 pairs of texts", bad == 0, std::to_string(bad) + " wrong");
    check("diff: and never half a character", halves == 0, std::to_string(halves) + " wrong");

    // The caret stays by its text: behind the same letter, whatever the spacing does.
    const auto letters = [](const std::string& s, std::size_t to) {
        return std::count_if(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(to), [](char c) { return c != ' ' && c != '\n' && c != '\t'; });
    };
    int lost = 0, strayed = 0;
    for (int i = 0; i < 5000; ++i) {
        std::string a, b;
        for (int n = 0; n < 12; ++n) {
            const std::string word = bits[rng() % 2] + std::string(1, static_cast<char>('a' + rng() % 26));
            const auto gap = [&] { std::string s; for (auto k = rng() % 4; k > 0; --k) s += " \n"[rng() % 2]; return s; };
            a += gap() + word;
            b += gap() + word;
        }
        const auto edits = core::edits_between(a, b);
        for (std::size_t at = 0; at <= a.size(); ++at) {
            const auto to = core::place_after(a, edits, at);
            if (to > b.size() || letters(a, at) != letters(b, to)) { ++lost; continue; }
            const bool behind = at > 0 && a[at - 1] != ' ' && a[at - 1] != '\n';
            strayed += behind && (to == 0 || b[to - 1] == ' ' || b[to - 1] == '\n');
        }
    }
    check("caret: always between the same two letters", lost == 0, std::to_string(lost) + " wrong");
    check("caret: right behind the letter it was behind", strayed == 0, std::to_string(strayed) + " wrong");
    const auto put = [](const std::string& a, const std::string& b) {   // | is the caret
        const auto at = a.find('|');
        const std::string was = a.substr(0, at) + a.substr(at + 1);
        auto out = b;
        std::erase(out, '|');
        const auto edits = core::edits_between(was, out);
        return out.insert(core::place_after(was, edits, at), "|") == b;
    };
    check("caret: at the end of a line, the next one indented", put("foo;|\n  bar\n", "foo;|\n    bar\n"));
    check("caret: before a word that moves in", put("{\n  |bar\n", "{\n    |bar\n"));
    check("caret: a line is wrapped behind it", put("f(a,| b)", "f(a,|\n  b)"));
    check("caret: in spaces that go", put("foo;  |\nbar", "foo;|\nbar"));
    check("caret: far below a change", put("a\n\n\nb\nc|c\n", "a\n\nb\nc|c\n"));

    std::string big, wide;
    for (int i = 0; i < 100'000; ++i) {
        big += "  call(" + std::to_string(i) + ");\n";
        wide += "    call(" + std::to_string(i) + ");\n";
    }
    const auto from = std::chrono::steady_clock::now();
    const bool right = ok(big, wide) && ok(big, std::string(big.rbegin(), big.rend()));
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - from).count();
    check("diff: 100,000 lines, all indented; and two with nothing in common", right && took < 10000, std::to_string(took) + " ms");
}

void test_rules(const fs::path& root) {
    const auto f = [](const std::string& language, const std::string& path) {
        const auto* p = core::formatter_for(language, path);
        return p ? p->id : "(none)";
    };
    check("format: a language has its tool", f("cpphdr", "/a.hpp") == "cpp" && f("python3", "/a.py") == "python" && f("sh", "/run") == "sh" &&
          f("json", "/a.json") == "json" && f("xml", "/a.svg") == "xml" && f("cmake", "/CMakeLists.txt") == "cmake");
    check("format: the rest is only tidied", f("markdown", "/a.md") == "other" && f("", "") == "other" && f("rust", "/a.rs") == "other");
    check("format: not where spaces mean something", f("diff", "/x") == "(none)" && f("", "/a.TSV") == "(none)" && f("", "/a.patch") == "(none)");
    check("format: one value to a line stays that way", f("json", "/a.jsonl") == "other");

    const std::string fedora = "NAME=\"Fedora Linux\"\nID=fedora\n", mint = "ID=linuxmint\nID_LIKE=\"ubuntu debian\"\n";
    check("install: Fedora", core::install_line(by_id("cpp"), fedora) == "sudo dnf install clang-tools-extra");
    check("install: something like Ubuntu", core::install_line(by_id("cpp"), mint) == "sudo apt install clang-format");
    check("install: unknown, so no guess", core::install_line(by_id("cpp"), "ID=plan9\n").empty());
    for (const auto& x : core::formatters())
        if (!x.tool.empty()) check("install: every system has a line: " + x.id, !x.fedora.empty() && !x.debian.empty() && !x.arch.empty());

    check("tidy: line ends and the last newline", core::tidy("a  \n\t\nb\t", false) == "a\n\nb\n");
    check("tidy: each line keeps its own ending", core::tidy("a \r\nb \nc", false) == "a\r\nb\nc\n");
    check("tidy: Markdown's line break stays", core::tidy("a  \nb \n   \n", true) == "a  \nb\n\n");
    check("tidy: an empty file stays empty", core::tidy("", false).empty());

    check("indent: found", core::indent_of("a\n  b\n    c\n  d\n") == 2 && core::indent_of("a\n    b\nc\n    d\n") == 4 &&
          core::indent_of("a\n\tb\n") == 0 && !core::indent_of("a\nb\n"));

    // Whose project is it? A .clang-format in the home folder is nobody's.
    const fs::path home = root / "home", repo = home / "repo", in = repo / "src";
    fs::create_directories(in);
    fs::create_directories(repo / ".git");
    const Env h("HOME", home.string());
    const core::Formatter cpp = by_id("cpp");
    const std::string file = (in / "a.cpp").string();
    check("on save: C++ without a .clang-format, no", !core::formats_on_save(cpp, {}, file) && !core::formats_on_save(cpp, "yes", file));
    spill(home / ".clang-format", "BasedOnStyle: LLVM\n");
    check("on save: the home folder's is not the project's", !core::formats_on_save(cpp, {}, file) && !core::formats_on_save(cpp, {}, (home / "a.cpp").string()));
    check("format: but the key uses it", core::format_command(job("cpp", file, "x"), "t").args.back() == "--style=file");
    spill(repo / ".clang-format", "BasedOnStyle: LLVM\n");
    check("on save: with one, yes, until it is switched off", core::formats_on_save(cpp, {}, file) && !core::formats_on_save(cpp, "no", file));
    check("on save: the others are off until switched on", !core::formats_on_save(by_id("json"), {}, "/a.json") &&
          core::formats_on_save(by_id("json"), "yes", "/a.json") && !core::formats_on_save(by_id("other"), {}, "/a"));
    fs::remove(home / ".clang-format");

    using V = std::vector<std::string>;
    const std::string sh = (in / "a.sh").string();
    check("command: the script's own indent", core::format_command(job("sh", sh, "if x\n  y\nfi\n"), "t").args == V{"t", "-i", "2", "-filename", sh, "-"});
    spill(repo / ".editorconfig", "");
    check("command: or the project's settings", core::format_command(job("sh", sh, "if x\n  y\nfi\n"), "t").args == V{"t", "-filename", sh, "-"});
    check("command: run where the file is", core::format_command(job("sh", sh, ""), "t").folder == in.string());

    check("json: spacing and escapes are not news", core::same_json(R"({"a":[1.50,"\u00e9\/"],"b":1e2})", "{ \"a\" : [ 1.5, \"é/\" ],\n\"b\": 100 }"));
    check("json: 😀 either way", core::same_json(R"("\ud83d\ude00")", "\"😀\""));
    check("json: a changed number is", !core::same_json("12345678901234567890", "12345678901234567000") && !core::same_json("[0.1]", "[0.10000000000000001]"));
    check("json: a lost name is", !core::same_json(R"({"a":1,"a":2})", R"({"a":2})"));
    check("json: so is anything else", !core::same_json("[1]", "[1") && !core::same_json("\"a\"", "a") && !core::same_json("\"a b\"", "\"ab\"") && !core::same_json("-0", "0"));
}

void test_answers(const fs::path& root) {
    // Stand-ins for the tools, first on the PATH.
    const fs::path bin = root / "bin", dir = root / "a; rm -rf x";
    fs::create_directories(bin);
    fs::create_directories(dir);
    const char* path = std::getenv("PATH");
    const Env p("PATH", bin.string() + ":" + (path ? path : "/usr/bin:/bin"));
    const Env h("HOME", (root / "nobody").string());
    const std::string file = (dir / "a.json").string();
    const auto j = job("json", file, "{\"a\":1}\n");
    const auto answer = [&](const std::string& body) { script(bin / "jq", body); return core::format(j); };

    auto r = answer("cat; echo");
    check("answer: taken", r.end == End::Changed && result(j, r) == "{\"a\":1}\n\n");
    check("answer: the same is said to be", answer("cat").end == End::Same);
    r = answer("echo '{}'; echo \"$PWD/a.json:1:2: no\" >&2; exit 1");
    check("answer: a failure is not taken, whatever came out", r.end == End::Failed && r.edits.empty());
    check("answer: and its message is short and readable", r.why == "a.json:1:2: no", r.why);
    r = answer("printf '\\033[1;31mbad\\033[0m thing' >&2; exit 1");
    check("answer: without its colours", r.why == "bad thing", r.why);
    r = answer("exit 4");
    check("answer: a silent failure is still said", r.end == End::Failed && !r.why.empty(), r.why);
    for (const auto* body : {"exit 0", "echo; echo", "kill -KILL $$", "printf 'a\\0b'", "printf '\\377\\376'", "echo '{\"a\":2}'"}) {
        r = answer(body);
        check(std::string("answer: never taken: ") + body, r.end == End::Failed && r.edits.empty() && !r.why.empty(), r.why);
    }
    script(bin / "jq", "sleep 20");
    auto slow = j;
    slow.timeout = 200ms;
    check("answer: too slow is a failure", core::format(slow).end == End::Failed);
    check("answer: stopped is nobody's fault", core::format(j, [] { return true; }).end == End::Stopped);
    script(bin / "jq", "printf '{\\r\\n\"a\":1}\\r\\n'");
    r = core::format(j);
    check("answer: line endings are the file's", result(j, r) == "{\n\"a\":1}\n", result(j, r));
    auto blank = j;
    blank.text = " \n";
    check("answer: nothing but space is left alone", core::format(blank).end == End::Same);

    script(bin / "jq", "exit 0");
    {
        const Env none("PATH", (root / "nothing").string());
        check("tool: missing is its own answer", core::format(j).end == End::Missing);
        fs::create_directories(root / "nobody/go/bin");
        script(root / "nobody/go/bin/jq", "/bin/cat");
        check("tool: found in ~/go/bin off the PATH", core::format(j).end == End::Same);
        const Env dot("PATH", ".:");
        check("tool: never the project's own folder", core::find_program("cmake_install.cmake").empty() && core::find_program("naomi_selftest").empty());
    }

    // xmllint never sees the first line, and its own is taken off.
    script(bin / "xmllint", "echo '<?xml version=\"1.0\" encoding=\"UTF-8\"?>'; cat");
    auto x = job("xml", "", "<?xml version='1.0' encoding='ISO-8859-1'?>\n<a>é</a>\n");
    r = core::format(x);
    check("xml: the first line is the file's own", r.end == End::Same, result(x, r));
    x.text = "<a>é</a>\n";
    check("xml: and none is added", core::format(x).end == End::Same);
}

void test_real(const fs::path& root) {
    const auto turns = [&](const std::string& id, const std::string& name, const std::string& text, const std::string& want) {
        const auto& tool = by_id(id).tool;
        if (core::find_program(tool).empty()) { skip("real: " + tool, "not installed"); return; }
        auto j = job(id, name.empty() ? "" : (root / name).string(), text);
        const auto r = core::format(j);
        const auto got = result(j, r);
        check("real: " + tool + (name.empty() ? ", never saved" : ", " + name), r.end == End::Changed && got == want, r.why + got);
        j.text = got;
        check("real: " + tool + " is content with it", core::format(j).end == End::Same);
        if (id == "xml" || id == "json" || id == "python" || id == "sh") {
            j.text = id == "xml" ? "<a><b></a>" : id == "json" ? "{\"a\":" : id == "python" ? "def (:\n" : "if then (\n";
            const auto e = core::format(j);
            check("real: " + tool + " says what is wrong", e.end == End::Failed && !e.why.empty() && e.edits.empty(), e.why);
        }
    };
    turns("cpp", "a.cpp", "int main(){\n    return  0;}\n", "int main() { return 0; }\n");
    turns("cpp", "", "struct A{\npublic:\n    int  a;\n    int b;};\n", "struct A {\npublic:\n    int a;\n    int b;\n};\n");
    turns("python", "a.py", "x = { 'é':1 }\n", "x = {\"é\": 1}\n");
    turns("sh", "a.sh", "if true;then\n  echo  é\nfi\n", "if true; then\n  echo é\nfi\n");
    turns("cmake", "CMakeLists.txt", "project( x )\nset(A   b)\n", "project(x)\nset(A b)\n");
    turns("json", "a.json", "{\"b\":1.0,\n    \"a\":[\"é\"]}\n", "{\n    \"b\": 1.0,\n    \"a\": [\n        \"é\"\n    ]\n}\n");
    turns("xml", "a.svg", "<svg><g   a='1'><p>é &amp; <!-- c --></p></g></svg>\n",
          "<svg>\n  <g a=\"1\">\n    <p>é &amp; <!-- c --></p>\n  </g>\n</svg>\n");
    turns("xml", "b.xml", "<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?>\n<a><b>é</b></a>\n",
          "<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?>\n<a>\n  <b>é</b>\n</a>\n");
}

}  // namespace

void test_format() {
    const fs::path root = fs::temp_directory_path() / ("naomi_selftest_format_" + std::to_string(::getpid()));
    fs::remove_all(root);
    fs::create_directories(root / "real");
    test_proc(root);
    test_diff();
    test_rules(root);
    test_answers(root);
    test_real(root / "real");
    fs::remove_all(root);
}
