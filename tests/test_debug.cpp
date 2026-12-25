#include "core/Dap.hpp"
#include "core/DebugPlan.hpp"
#include "core/Proc.hpp"
#include "core/Rpc.hpp"
#include "json.hpp"
#include "selftest.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

// Debugging. First against this program itself, started as `naomi_selftest --gdb MODE`,
// which does what a real gdb seldom does; then against the real one, on a program
// compiled here. NAOMI_TEST_GDB=/path/to/gdb tries another.

namespace core = naomi::core;
namespace fs = std::filesystem;
using namespace std::chrono_literals;
using nlohmann::json;
using Clock = std::chrono::steady_clock;
using State = core::Dap::State;
using Step = core::Dap::Step;

// ── The fake ───────────────────────────────────────────────────────────────

// Modes: well, mute (never answers), old (doesn't know "dap"), rubbish, crash (at a step),
// frozen (from the first step on), odd (answers that are not what they should be),
// refuses (to start), notstopped (as gdb 14 and 15: no new lines while it runs).
int fake_gdb(const std::string& mode) {
    if (mode == "old") { std::cerr << "Interpreter `dap' unrecognized\n"; return 1; }
    int seq = 0;
    const auto put = [&](json j) {
        if (j.is_object()) j["seq"] = ++seq;
        const std::string s = core::frame(j.dump());
        if (::write(1, s.data(), s.size()) != static_cast<ssize_t>(s.size())) std::exit(1);
    };
    const auto event = [&](const std::string& what, const json& body) { put({{"type", "event"}, {"event", what}, {"body", body}}); };
    core::Frames in;
    char buf[65536];
    bool runs = false;
    int looks = 0;
    for (;;) {
        const auto n = ::read(0, buf, sizeof buf);
        if (n <= 0) return 0;
        in.feed({buf, static_cast<std::size_t>(n)});
        while (const auto body = in.next()) {
            const json m = json::parse(*body);
            const std::string c = m.value("command", "");
            const json& a = m["arguments"];
            const auto answer = [&](const json& b, bool ok = true) { put({{"type", "response"}, {"request_seq", m["seq"]}, {"command", c}, {"success", ok}, {"message", ok ? "" : "no such thing"}, {"body", b}}); };
            if (mode == "mute") continue;
            if (mode == "rubbish") { std::cout << "GNU gdb\r\n\r\n" << std::flush; continue; }
            if (c == "evaluate" && a.value("expression", "").starts_with("python naomi_look")) {
                json rows = json::array({{{"n", "a"}, {"p", "a"}, {"v", std::to_string(++looks)}, {"t", "int"}}});
                if (mode == "odd") rows = {5, "x", nullptr, {{"n", 7}, {"c", {1, {{"c", "x"}}}}}, {{"v", {1}}, {"m", 1}}};
                answer({{"result", mode == "notstopped" ? "Traceback" : "warning: x\nnaomi: is said\nnaomi:" + rows.dump() + "\n"}});
            } else if (c == "evaluate") answer({{"result", a["expression"] == "output $_gdb_major" ? "17" : "void"}});
            else if (c == "setBreakpoints") {
                if (mode == "notstopped" && runs) { answer(nullptr, false); continue; }
                json all = json::array();
                for (const auto& b : a["breakpoints"]) {
                    const int line = b["line"];
                    all.push_back({{"id", line}, {"verified", line < 100}, {"line", line + 1}});
                }
                if (mode == "odd") all = {5, "x", nullptr, {{"id", "seven"}, {"line", -3}, {"verified", 1}}};
                answer({{"breakpoints", all}});
            } else if (c == "configurationDone") {
                answer(nullptr);
                if (mode == "refuses") continue;
                event("process", {{"name", "x"}});
                runs = true;
                if (mode == "odd") {
                    put(5);
                    event("stopped", nullptr);
                    event("breakpoint", {{"breakpoint", 7}});
                    event("breakpoint", {{"reason", "changed"}, {"breakpoint", {{"id", 99999}, {"line", 1}}}});
                } else if (mode != "notstopped") { runs = false; event("stopped", {{"threadId", 3}, {"reason", "breakpoint"}}); }
            } else if (c == "launch") answer(nullptr, mode != "refuses");
            else if (c == "stackTrace") {
                if (mode == "odd") answer({{"stackFrames", {1, {{"name", 5}, {"line", "x"}, {"source", 9}}, {{"name", "f"}, {"line", 1e30}, {"source", {{"path", "/no/such/file"}}}}}}});
                else answer({{"stackFrames", {{{"name", "thread " + a["threadId"].dump()}, {"line", 4}, {"source", {{"path", "/etc/passwd"}}}}}}});
            } else if (c == "pause") { answer(nullptr); runs = false; event("stopped", {{"threadId", 1}, {"reason", "pause"}}); }
            else if (c == "terminate") {
                if (mode == "frozen") for (;;) ::pause();
                answer(nullptr);
                event("exited", {{"exitCode", 0}});
            } else if (c == "disconnect") { answer(nullptr); return 0; }
            else if (c == "stepOut") answer(nullptr, false);
            else if (c == "next" || c == "continue") {
                if (mode == "crash") ::raise(SIGSEGV);
                if (mode == "frozen") for (;;) ::pause();
                answer(nullptr);
                runs = true;
                if (c == "next") { runs = false; event("stopped", {{"threadId", 3}, {"reason", "step"}}); }
                else if (mode != "notstopped") { event("exited", {{"exitCode", 7}}); event("terminated", nullptr); }
            } else answer(nullptr);
        }
        if (in.broken()) return 1;
    }
}

namespace {

struct Session {
    std::mutex lock;
    std::condition_variable rung;
    int news = 0;
    std::unique_ptr<core::Dap> dap;

    Session(core::Command c, core::Dap::Program p, core::Dap::Stops stops, std::chrono::milliseconds patience = 30s) {
        dap = std::make_unique<core::Dap>(std::move(c), std::move(p), std::move(stops), [this] {
            const std::lock_guard hold(lock);
            ++news;
            rung.notify_all();
        }, patience);
    }
    explicit Session(const std::string& mode, core::Dap::Stops stops = {}, std::chrono::milliseconds patience = 10s)
        : Session(core::Command{{"/proc/" + std::to_string(::getpid()) + "/exe", "--gdb", mode}}, {{"/bin/true"}, {}, "/tmp"}, std::move(stops), patience) {}

    bool until(const std::function<bool(const core::Dap::Now&)>& good, std::chrono::milliseconds most = 20s) {
        const auto end = Clock::now() + most;
        while (!good(dap->now())) {
            if (Clock::now() >= end) return false;
            std::unique_lock hold(lock);
            const int had = news;
            rung.wait_until(hold, std::min(end, Clock::now() + 50ms), [&] { return news != had; });
        }
        return true;
    }
    // The next stop after `had` of them; "" if it ended or nothing came.
    std::string stop(int had) {
        until([&](const auto& n) { return (n.state == State::Stopped && n.stops > had) || n.state == State::Ended; });
        const auto n = dap->now();
        if (n.state != State::Stopped || n.stops <= had) return "";
        const auto& f = n.frames;
        return n.reason + " " + (f.empty() ? "?" : fs::path(f[0].path).filename().string() + ":" + std::to_string(f[0].line) + " " + f[0].name);
    }
    // What is known where it stands: "name=value", a "+" if there is more in it, "!" if it has changed, inside two spaces.
    std::string vars(core::Dap::Look what = {}) {
        what.stop = dap->now().stops;
        dap->look(what);
        std::string out;
        for (int calm = 0; calm < 2; ++calm) {   // the first may be the one it took by itself
            until([](const auto& n) { return n.vars != nullptr; });
            std::this_thread::sleep_for(150ms);
        }
        const auto n = dap->now();
        if (n.vars) for (const auto& v : *n.vars) {
            using Kind = core::Dap::Var::Kind;
            out += std::string(static_cast<std::size_t>(v.depth) * 2, ' ') + (v.kind == Kind::Watch ? "?" : v.kind == Kind::Returned ? "<" : "") + v.name + "=" +
                   (v.kind == Kind::Late ? "(late)" : v.kind == Kind::More ? "(more)" : v.value) + (v.opens && !v.open ? "+" : "") + (v.changed ? "!" : "") + "\n";
        }
        return out;
    }
    std::string then(Step s) {
        const int had = dap->now().stops;
        return dap->step(s) ? stop(had) : "not standing still";
    }
    bool ended() { return until([](const auto& n) { return n.state == State::Ended; }); }
};

void test_line() {
    const auto told = [](const std::string& line) {
        const auto r = core::parse_run_line(line, "/home/s");
        std::string out;
        for (const auto& [k, v] : r.env) out += k + "=" + v + ";";
        for (const auto& a : r.args) out += "[" + a + "]";
        return r.why.empty() ? out : r.why;
    };
    const std::vector<std::pair<std::string, std::string>> all = {
        {"./build/naomi .. -x", "[./build/naomi][..][-x]"},
        {"  a   b\t", "[a][b]"},
        {"A=1 B= C_2='x y' run D=4", "A=1;B=;C_2=x y;[run][D=4]"},
        {"run 'a b' \"c d\" e\\ f '' g\"h\"i", "[run][a b][c d][e f][][ghi]"},
        {"run \"a\\\"b\\n\\$\" 'c\\d'", "[run][a\"b\\n$][c\\d]"},
        {"~/bin/x ~ a~ ~b P=~/c", "[/home/s/bin/x][/home/s][a~][~b][P=~/c]"},
        {"P=~/c ~/x", "P=/home/s/c;[/home/s/x]"},
        {"'A=1' x", "[A=1][x]"},
        {"./a=b 1=2", "[./a=b][1=2]"},
        {"x; rm -rf $HOME && `y` > z", "[x;][rm][-rf][$HOME][&&][`y`][>][z]"},
        {"", "No program is named"}, {"A=1", "No program is named"}, {"x 'a", "The ' isn't closed"}, {"x \"a\\\"", "The \" isn't closed"},
    };
    for (const auto& [line, want] : all) check("run line: " + line, told(line) == want, told(line));
    std::string odd;
    for (const std::string w : {"a", "a b", "it's", "", "~x", "A=b", "$x;y", "é\"\\"}) if (told("p " + core::quoted_word(w)) != "[p][" + w + "]") odd += w + " ";
    check("run line: quoted, and back", odd.empty(), odd);
}

void test_plan(const fs::path& dir) {
    core::DebugPlan p;
    const auto set = [&](const std::string& path, int line) { p.put(core::DebugPlan::stop_id(p.new_stop()), core::DebugPlan::stop_value(path, line)); };
    set("/p/b c.cpp", 9);
    set("/p/b c.cpp", 3);
    set("/p/a.cpp", 5);
    p.put(core::DebugPlan::run_id("/p"), "./x 'a b'");
    const auto told = [](const core::DebugPlan& d) {
        std::string out;
        for (const auto& path : {"/p/a.cpp", "/p/b c.cpp", "/q/b c.cpp"}) for (const auto& s : d.of(path)) out += s.path + ":" + std::to_string(s.line) + " ";
        return out + d.run_line("/p");
    };
    check("plan: by file, in order", told(p) == "/p/a.cpp:5 /p/b c.cpp:3 /p/b c.cpp:9 ./x 'a b'", told(p));
    check("plan: its text moves it", p.settle(1, 12) && !p.settle(1, 12) && !p.settle(77, 1) && !p.settle(1, 0) && p.at("/p/b c.cpp", 12) == std::vector<int>{1});
    std::string why;
    const std::string file = dir / "deep/debug.json";
    check("plan: saved", p.save(file, why), why);
    core::DebugPlan q;
    q.load(file);
    check("plan: and there again", told(q) == "/p/a.cpp:5 /p/b c.cpp:3 /p/b c.cpp:12 ./x 'a b'", told(q));
    p.put(core::DebugPlan::watch_id("/p"), "a\nb + \"é\"");
    p.save(file, why);
    q.load(file);
    check("plan: what is watched, too", q.watches("/p") == std::vector<std::string>{"a", "b + \"é\""} && q.watches("/q").empty());
    q.moved("/p/b c.cpp", "/q/b c.cpp");
    check("plan: a renamed file takes them along", told(q) == "/p/a.cpp:5 /q/b c.cpp:3 /q/b c.cpp:12 ./x 'a b'", told(q));
    for (const std::string odd : {"", "[]", "{", "{\"stops\":5,\"programs\":[]}", "{\"stops\":[1,{\"path\":5,\"line\":1},{\"path\":\"/a\",\"line\":\"x\"},{\"path\":\"a\",\"line\":1},{\"path\":\"/a\",\"line\":0},{\"path\":\"/a\",\"line\":99999999999}]}"}) {
        std::ofstream(file) << odd;
        q.load(file);
        check("plan: nonsense is none: " + odd.substr(0, 30), q.stops().empty());
    }
}

void test_programs(const fs::path& dir, bool compiled) {
    using Kind = core::Built::Kind;
    std::ofstream(dir / "script.sh") << "#!/bin/sh\n";
    check("program: not there, not allowed", core::look_at_program(dir / "nothing").kind == Kind::None && core::look_at_program(dir).kind == Kind::None && core::look_at_program(dir / "script.sh").kind == Kind::NotAllowed);
    fs::permissions(dir / "script.sh", fs::perms::owner_all);
    check("program: a script is none", core::look_at_program(dir / "script.sh").kind == Kind::Script);
    const auto me = core::look_at_program("/proc/self/exe");
    check("program: this is one, with its lines", me.kind == Kind::Program && !me.library && me.lines);
    fs::create_directories(dir / "elf");
    {
        std::ifstream in("/proc/self/exe", std::ios::binary);
        std::string head(4096, '\0');
        in.read(head.data(), 4096);
        std::ofstream(dir / "elf/short", std::ios::binary) << head.substr(0, 20);
        std::ofstream(dir / "elf/cut", std::ios::binary) << head;
        for (std::size_t i = 16; i < 64; ++i) head[i] = static_cast<char>(0xff);
        std::ofstream(dir / "elf/wild", std::ios::binary) << head;
        for (const char* n : {"short", "cut", "wild"}) {
            fs::permissions(dir / "elf" / n, fs::perms::owner_all);
            check(std::string("program: half a file does no harm: ") + n, core::look_at_program(dir / "elf" / n).kind == Kind::Program);
        }
    }
    if (!compiled) return;
    const fs::path p = dir / "pro ject";
    fs::create_directories(p / "build/CMakeFiles/3.28/CompilerIdCXX");
    for (const char* to : {"build/pro ject", "build/pro_selftest", "build/other", "build/CMakeFiles/3.28/CompilerIdCXX/a.out"}) fs::copy_file(dir / "prog", p / to);
    fs::copy_file(dir / "script.sh", p / "build.sh");
    fs::last_write_time(p / "build/other", fs::file_time_type::clock::now() - 1h);
    std::string found;
    for (const auto& f : core::built_programs(p.string())) found += f + " ";
    check("programs: the project's own first, its tests last, CMake's not", found == "./'build/pro ject' ./build/other ./build/pro_selftest ", found);
    check("programs: none is none", core::built_programs("").empty() && core::built_programs((dir / "nothing").string()).empty());
}

void test_fake() {
    {
        Session s("well", {{"/a", {4, 200}}});
        check("dap: stops, and says where", s.stop(0) == "breakpoint passwd:4 thread 3", s.stop(0));
        auto n = s.dap->now();
        check("dap: what the variables are worth", s.vars().starts_with("a="), s.vars());
        check("dap: which lines have code", (n.bound[{"/a", 4}].known && n.bound[{"/a", 4}].line == 5 && !n.bound[{"/a", 200}].known), std::to_string(n.bound.size()));
        check("dap: a step", s.then(Step::Over) == "step passwd:4 thread 3");
        const auto after = s.vars();
        check("dap: and what has changed by it", after.ends_with("!\n"), after);
        check("dap: one it can't do leaves it where it is", s.then(Step::Out) == "refused passwd:4 thread 3");
        s.dap->stop_at({{"/b", {1}}});
        check("dap: other lines", s.until([](auto now) { return now.bound.size() == 1 && now.bound.contains({"/b", 1}); }));
        check("dap: no pause while it stands", !s.dap->pause());
        s.dap->step(Step::Go);
        check("dap: nor a step while it runs", !s.dap->step(Step::Over));
        check("dap: its exit code", s.ended() && s.dap->now().code == 7 && s.dap->now().trouble.empty(), s.dap->now().trouble);
        check("dap: and then nothing more", !s.dap->step(Step::Go) && !s.dap->pause());
        s.dap->end();
    }
    {
        Session s("notstopped");
        s.until([](const auto& n) { return n.state == State::Running; });
        s.dap->stop_at({{"/a", {4}}});
        std::this_thread::sleep_for(200ms);
        const bool none = s.dap->now().bound.empty();
        s.dap->pause();
        const auto none_read = s.stop(0).empty() ? "" : s.vars();
        check("dap: a look that failed says so", none_read.starts_with("=gdb could not read the variables"), none_read);
        check("dap: lines an older gdb won't take now, it gets when it stops", none && s.stop(0).starts_with("pause") && s.until([](auto n) { return n.bound.contains({"/a", 4}); }));
    }
    {
        Session s("odd", {{"/a", {4, 5, 6, 7}}});
        const auto at = s.stop(0);
        s.vars();
        const auto n = s.dap->now();
        bool any = false;
        for (const auto& [k, b] : n.bound) any = any || b.known;
        check("dap: answers that are none do no harm", !at.empty() && !any && n.frames.size() == 3 && n.frames[2].path.empty(), at);
    }
    const auto trouble = [](Session& s) { return s.ended() ? s.dap->now().trouble : "(still there)"; };
    {
        Session s("old");
        check("dap: a gdb that is too old", trouble(s).starts_with("gdb 14 or later") && trouble(s).find("unrecognized") != std::string::npos, trouble(s));
        Session r("rubbish");
        check("dap: one that isn't gdb", trouble(r).starts_with("gdb 14 or later"), trouble(r));
        Session m("mute", {}, 300ms);
        check("dap: one that says nothing", trouble(m).starts_with("exe stopped answering"), trouble(m));
        Session no(core::Command{{"/no/such/gdb"}}, {{"/bin/true"}, {}, "/tmp"}, {});
        check("dap: none at all", trouble(no).find("could not be started") != std::string::npos, trouble(no));
        Session f("refuses");
        check("dap: a program it won't start", trouble(f) == "gdb could not start it: no such thing", trouble(f));
    }
    {
        Session s("crash");
        s.stop(0);
        s.dap->step(Step::Over);
        check("dap: gdb crashes", trouble(s).find("crashed") != std::string::npos, trouble(s));
        Session f("frozen", {}, 300ms);
        f.stop(0);
        f.dap->step(Step::Over);
        std::this_thread::sleep_for(500ms);
        const bool waits = f.dap->now().state == State::Running;   // a program may run for hours
        f.dap->end();
        check("dap: gdb freezes, and Stop still stops it", waits && f.ended() && f.dap->now().trouble.empty(), f.dap->now().trouble);
        const auto begin = Clock::now();
        { Session q("frozen"); q.stop(0); q.dap->step(Step::Over); std::this_thread::sleep_for(100ms); }
        check("dap: leaving waits for nobody", Clock::now() - begin < 3s);
    }
}

const char* kProgram = R"(#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

int twice(int n) {
    int r = n * 2;
    return r;
}

int main(int argc, char** argv) {
    if (argc > 1 && !std::strcmp(argv[1], "crash")) {
        int* p = nullptr;
        *p = 1;
    }
    if (argc > 1 && !std::strcmp(argv[1], "loop"))
        for (;;) usleep(1000);
    // a comment
    int a = 3;
    int b = twice(a);
    std::printf("%d", b);
    for (int i = 1; i < argc; ++i) std::printf("|%s", argv[i]);
    const char* v = getenv("NAOMI_X");
    std::printf("|%s|%d\n", v ? v : "-", getenv("COLUMNS") != nullptr);
    char line[50];
    if (argc > 1 && !std::strcmp(argv[1], "ask")) std::printf("got %s", fgets(line, 50, stdin));
    return 5;
}
)";

const char* kVars = R"(#include <map>
#include <string>
#include <vector>
struct Shape { virtual ~Shape() = default; int id = 1; };
struct Round : Shape { double r = 2.5; };
struct Node { int v; Node* next; };
int calls = 0;
int called(int n) { ++calls; return n; }
int twice(int n) {
    int r = n * 2;
    return r;
}
template <class T> T& wild(long a, long b) { static long raw[4]; raw[0] = a; raw[1] = raw[2] = b; return *reinterpret_cast<T*>(raw); }
int main(int argc, char** argv) {
    int n = 3;
    std::vector<int> v{1, 2, 3};
    std::map<std::string, int> m{{"a b", 5}};
    std::string s = "it's \"é\"";
    Shape* shape = new Round;
    Node last{2, nullptr}, node{1, &last};
    Node* bad = reinterpret_cast<Node*>(16);
    std::vector<int>& endless = wild<std::vector<int>>(reinterpret_cast<long>(&calls), 0x7ffffffff000);
    int big[300] = {};
    n = twice(n);
    v[1] = 7;
    {
        int n = 9;
        n += called(argc);
    }
    auto lambda = [&, n](int q) {
        return n + q + node.v;
    };
    n = lambda(1);
    delete shape;
    return argc + big[5] + (argv && bad && endless.data()) + n + calls;
}
)";

// A terminal, and what was written in it.
struct Tty {
    int master = ::posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC | O_NONBLOCK), slave = -1;
    std::string name;
    Tty() {
        ::grantpt(master);
        ::unlockpt(master);
        char n[64] = "";
        ::ptsname_r(master, n, sizeof n);
        name = n;
        slave = ::open(n, O_RDWR | O_NOCTTY | O_CLOEXEC);
    }
    ~Tty() { ::close(slave); ::close(master); }
    std::string read_until(const std::string& what) {
        std::string all;
        char buf[4096];
        for (int i = 0; i < 200 && all.find(what) == std::string::npos; ++i) {
            const auto n = ::read(master, buf, sizeof buf);
            if (n > 0) all.append(buf, static_cast<std::size_t>(n));
            else std::this_thread::sleep_for(10ms);
        }
        return all;
    }
};

void test_real(const fs::path& dir, const std::string& gdb) {
    const std::string src = dir / "a b/prog.cpp";   // spaces, where gdb's own prompt minds them
    const auto program = [&](std::vector<std::string> args) {
        args.insert(args.begin(), (dir / "a b/prog").string());
        return core::Dap::Program{args, {"PATH=/usr/bin", "NAOMI_X=x y"}, dir.string()};
    };
    {
        Tty tty;
        Session s(core::gdb_command(gdb, tty.name), program({"ask", "$HOME;ls 'a\"", ""}), {{src, {18}}});
        const auto at = s.stop(0);
        check("gdb: stops at a line, or the next with code", at == "breakpoint prog.cpp:19 main", at + s.dap->now().trouble);
        if (at.empty()) return;
        auto n = s.dap->now();
        check("gdb: and says which", n.bound[{src, 18}].known && n.bound[{src, 18}].line == 19, std::to_string(n.bound[{src, 18}].line));
        check("gdb: over", s.then(Step::Over) == "step prog.cpp:20 main");
        check("gdb: in", s.then(Step::In) == "step prog.cpp:7 twice(int)" || s.dap->now().frames[0].line == 7, s.dap->now().frames[0].name);
        check("gdb: the stack", s.dap->now().frames.size() == 2 && s.dap->now().frames[1].line == 20 && s.dap->now().frames[1].path == src);
        const auto out = s.then(Step::Out);
        check("gdb: out", out.starts_with("step prog.cpp:20 main"), out);
        const auto no = s.then(Step::Out);
        check("gdb: not out of main", no == "refused prog.cpp:20 main", no);
        s.dap->stop_at({{src, {24}}});
        const auto next = s.then(Step::Go);
        check("gdb: goes on to a new one", next == "breakpoint prog.cpp:24 main", next);
        s.dap->step(Step::Go);
        const auto said = tty.read_until("\n");
        check("gdb: its arguments, as given; its terminal; its variables", said == "6|ask|$HOME;ls 'a\"||x y|0\r\n", said);
        if (::write(tty.master, "hello\n", 6) != 6) return;
        check("gdb: it reads what is typed", tty.read_until("got hello").find("got hello") != std::string::npos);
        check("gdb: and ends with its exit code", s.ended() && s.dap->now().code == 5 && s.dap->now().trouble.empty(), s.dap->now().trouble);
    }
    {
        Session s(core::gdb_command(gdb, ""), program({"loop"}), {});
        const bool runs = s.until([](const auto& n) { return n.state == State::Running; });
        std::this_thread::sleep_for(300ms);
        s.dap->pause();
        const auto at = s.stop(0);
        const auto n = s.dap->now();
        bool ours = false;
        for (const auto& f : n.frames) ours = ours || (f.path == src && f.line == 17);
        check("gdb: paused, and who called", runs && at.starts_with("pause") && ours, at);
        s.dap->step(Step::Go);
        std::this_thread::sleep_for(200ms);   // no hand is faster; gdb 16 lost one that came with the "continue", once in fifty
        s.dap->stop_at({{src, {17}}});
        // Before gdb 16 it takes a pause.
        if (!s.until([&](const auto& m) { return m.stops > n.stops; }, 1s)) s.dap->pause();
        check("gdb: a line set while it runs", !s.stop(n.stops).empty() && s.until([&](auto m) { return m.bound[{src, 17}].known; }), s.dap->now().reason);
        s.until([](const auto& m) { return m.state == State::Stopped; });
        const auto then = std::chrono::steady_clock::now();
        s.dap->end();
        check("gdb: stopped for good", s.ended() && s.dap->now().trouble.empty(), s.dap->now().trouble);
        check("gdb: and it was told so, not waited out", std::chrono::steady_clock::now() - then < 2500ms);
    }
    {
        Session s(core::gdb_command(gdb, ""), program({"loop"}), {});
        s.until([](const auto& n) { return n.state == State::Running; });
        s.dap->end();
        check("gdb: stopped while it runs", s.ended() && s.dap->now().trouble.empty(), s.dap->now().trouble);
    }
    {
        Session s(core::gdb_command(gdb, ""), program({"crash"}), {});
        const auto at = s.stop(0);
        check("gdb: a crash, where it is", at == "signal prog.cpp:14 main" && s.dap->now().signal == SIGSEGV, at);
        s.dap->step(Step::Go);
        check("gdb: and what of", s.ended() && s.dap->now().signal == SIGSEGV && !s.dap->now().code);
    }
    const std::string run = "loop-" + std::to_string(::getpid());
    { Session s(core::gdb_command(gdb, ""), program({"loop", run}), {}); s.until([](const auto& n) { return n.state == State::Running; }); }
    std::this_thread::sleep_for(200ms);
    core::Command ps{{"pgrep", "-f", run}};
    check("gdb: Naomi quits, and the program goes with it", core::run(ps).out.empty(), core::run(ps).out);
}

void test_vars(const fs::path& dir, const core::Command& gdb) {
    const std::string src = dir / "vars.cpp";
    std::ofstream(src) << kVars;
    const core::Command c{{core::find_program("c++"), "-std=c++17", "-g", "-O0", src, "-o", (dir / "vars").string()}};
    if (!core::run(c).ok()) { check("vars: compiled", false); return; }
    const auto line = [](const std::string& what) {
        const std::string all = kVars;
        return static_cast<int>(std::count(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(all.find(what)), '\n')) + 1;
    };
    const auto has = [](const std::string& all, const std::string& row) { return ("\n" + all).find("\n" + row) != std::string::npos; };
    const int at_twice = line("n = twice(n)"), in_lambda = line("return n + q");
    Session s(gdb, {{(dir / "vars").string()}, {"PATH=/usr/bin", "LC_ALL=C.UTF-8"}, dir.string()}, {{src, {at_twice, line("int n = 9"), in_lambda}}});
    core::Dap::Look look;
    look.watches = {"n + 1", "n = 5", "called(1)", "nothing", "node.next->v", "n +"};
    s.stop(0);
    auto all = s.vars(look);
    check("vars: a number", has(all, "n=3\n") && has(all, "argc=1\n"), all);
    check("vars: what is watched comes first", all.starts_with("?n + 1=4\n") && has(all, "?node.next->v=2\n"));
    check("vars: a watch changes nothing, and calls nothing", has(all, "?n = 5=it would change the program") && has(all, "?called(1)=it would call a function"), all);
    check("vars: one that makes no sense here", has(all, "?nothing=there is no nothing here\n") && has(all, "?n +=A syntax error"));
    check("vars: nothing is shut open, or lost", has(all, "node={v = 1, next = 0x") && all.find("\n  ") == std::string::npos);
    const auto begin = Clock::now();
    if (has(all, "v=std::vector")) {
        check("vars: a vector, a map, a string, as they are meant", has(all, "v=std::vector of length 3, capacity 3 = {1, 2, 3}+\n") && has(all, "m=std::map with 1 element = {[\"a b\"] = 5}+\n") && has(all, "s=\"it's \\\""), all);
        look.open = {{"v", 2}, {"m", 100}, {"endless", 100}};
        all = s.vars(look);
        check("vars: what is in them, as much as is wanted", has(all, "  [0]=1\n  [1]=2\n  =(more)\n") && has(all, "  [\"a b\"]=5\n"), all);
        check("vars: a vector that isn't one, of billions", Clock::now() - begin < 10s && has(all, "endless="));
    } else skip("vars: a vector, a map, a string", "this gdb has no words for them");
    look.open = {{"shape", 9}, {"node", 9}, {"node\x1fnext", 9}, {"big", 100}, {"bad", 9}};
    all = s.vars(look);
    check("vars: a pointer to a base, and what is really there", has(all, "  Shape={") && has(all, "  r=2.5\n"), all);
    check("vars: inside of the inside", has(all, "  v=1\n  next=0x") && has(all, "    v=2\n    next=0x0\n"));
    check("vars: a long array, a hundred at a time", has(all, "  [99]=0\n  =(more)\n"));
    check("vars: a pointer to nowhere says so", has(all, "  v=Cannot access memory"), all);
    look = {};
    s.then(Step::In);
    all = s.vars(look);
    check("vars: in another function", has(all, "n=3\n") && !has(all, "v="), all);
    look.frame = 1;
    all = s.vars(look);
    check("vars: of who called it", has(all, "v=") && has(all, "argc=1") && s.dap->now().at == 1, all);
    s.then(Step::Over);
    check("vars: at the next stop it is the innermost again", has(s.vars(), "r=6!\n") && s.dap->now().at == 0, s.vars());
    s.then(Step::Out);
    all = s.vars();
    if (all.starts_with("<")) check("vars: what the function gave back", all.starts_with("<returned=6\n"), all);
    else skip("vars: what the function gave back", "gdb 14 doesn't say");
    s.then(Step::Over);
    all = s.vars();
    check("vars: what has changed since", has(all, "n=6!\n") && has(all, "argc=1\n"), all);
    s.then(Step::Go);
    s.then(Step::Over);
    all = s.vars();
    check("vars: one name, twice", has(all, "n=9") && has(all, "n (outer)=6"), all);
    s.then(Step::Go);
    all = s.vars();
    check("vars: in a lambda, what it has caught", has(all, "n=6\n") && has(all, "q=1\n") && has(all, "node=") && all.find("n=6\n") == all.rfind("n=6\n"), all);
    s.dap->step(Step::Go);
    // 1 + 0 + 1 + (6 + 1 + 1) + calls, which only the program itself has called
    check("vars: the program never knew", s.ended() && s.dap->now().code == 11, std::to_string(s.dap->now().code.value_or(-1)));
}

}  // namespace

void test_debug() {
    const fs::path dir = fs::temp_directory_path() / ("naomi_selftest_debug_" + std::to_string(::getpid()));
    fs::create_directories(dir / "a b");
    test_line();
    test_plan(dir);
    check("signals: in words", core::signal_words(SIGSEGV) == "SIGSEGV (Segmentation fault)" && core::signal_words(0) == "a signal", core::signal_words(SIGSEGV));
    for (const auto& [name, brief] : std::vector<std::pair<std::string, std::string>>{{"std::sort<a<int>, b>", "std::sort"}, {"a<b>::c<d>::e", "a::c::e"}, {"x::operator<", "x::operator<"},
             {"f<int>::operator-><char>", "f::operator-><char>"}, {"main()::<lambda(int)>", "main()::<lambda(int)>"}, {"", ""}, {"a<b", "a<b"}, {"main", "main"}})
        check("call: in brief: " + name, core::short_call(name) == brief, core::short_call(name));
    check("gdb: a name with a space, as its version wants it", core::typed_for_gdb("/a b/c", 15) == "/a\\ b/c" && core::typed_for_gdb("/a b/c", 17) == "/a b/c");

    std::ofstream(dir / "a b/prog.cpp") << kProgram;
    const std::string cxx = core::find_program("c++");
    core::Command c{{cxx, "-g", "-O0", (dir / "a b/prog.cpp").string(), "-o", (dir / "a b/prog").string()}};
    const bool compiled = !cxx.empty() && core::run(c).ok();
    if (compiled) fs::copy_file(dir / "a b/prog", dir / "prog");
    test_programs(dir, compiled);
    test_fake();
    const char* other = std::getenv("NAOMI_TEST_GDB");
    const std::string gdb = other ? other : core::find_program("gdb");
    if (gdb.empty() || !compiled) skip("gdb: a real one", gdb.empty() ? "it isn't installed" : "no compiler");
    else {
        test_real(dir, gdb);
        core::Command c = core::gdb_command(gdb, "");
        // One from elsewhere doesn't find the words for std::vector that came with the compiler.
        if (other) c.args.insert(c.args.begin() + 2, {"-iex", "add-auto-load-safe-path /usr/share/gdb/auto-load", "-iex", "add-auto-load-scripts-directory /usr/share/gdb/auto-load"});
        test_vars(dir, c);
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
}
