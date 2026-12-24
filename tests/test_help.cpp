#include "core/Lsp.hpp"
#include "core/Preview.hpp"
#include "core/Proc.hpp"
#include "core/Rpc.hpp"
#include "core/Servers.hpp"
#include "json.hpp"
#include "selftest.hpp"

#include <chrono>
#include <csignal>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

#include <unistd.h>

// Language servers. The one most of this talks to is this program itself, started
// as `naomi_selftest --server MODE`: it does what a real one never does on request.

namespace core = naomi::core;
namespace fs = std::filesystem;
using namespace std::chrono_literals;
using nlohmann::json;
using Clock = std::chrono::steady_clock;

// ── The fake ───────────────────────────────────────────────────────────────

// Finds "bad" in a text, wherever it is, and calls it an error. Modes: well, utf16,
// bare (says no version), asks, slow, deaf (reads no more after the start), mute (reads, but answers
// nothing), crash (at the word "crash"), rubbish.
int fake_server(const std::string& mode) {
    const auto put = [](const json& j) {
        const std::string s = core::frame(j.dump());
        for (std::size_t at = 0; at < s.size();) {
            const auto n = ::write(1, s.data() + at, s.size() - at);
            if (n <= 0) std::exit(1);
            at += static_cast<std::size_t>(n);
        }
    };
    core::Frames in;
    char buf[65536];
    int wrong = 0;
    for (;;) {
        const auto n = ::read(0, buf, sizeof buf);
        if (n <= 0) return 0;
        in.feed({buf, static_cast<std::size_t>(n)});
        while (const auto body = in.next()) {
            const json m = json::parse(*body);
            const std::string method = m.value("method", "");
            if (method == "initialize") {
                if (mode == "mute") continue;
                if (mode == "rubbish") { std::cout << "Hello! I am a server.\r\n\r\n" << std::flush; continue; }
                put({{"jsonrpc", "2.0"}, {"id", m["id"]}, {"result", {{"capabilities", {{"positionEncoding", mode == "utf16" ? "utf-16" : "utf-8"}}}}}});
                if (mode == "asks") put({{"jsonrpc", "2.0"}, {"id", "q1"}, {"method", "workspace/configuration"}, {"params", {{"items", {{{"section", "a"}}, {{"section", "b"}}}}}}});
                if (mode == "deaf") for (;;) ::pause();
            } else if (method == "textDocument/didOpen" || method == "textDocument/didChange") {
                const auto& d = m["params"]["textDocument"];
                const std::string text = method.ends_with("Open") ? d["text"] : m["params"]["contentChanges"][0]["text"];
                if (text.find("crash") != std::string::npos) ::raise(SIGSEGV);
                if (mode == "slow") std::this_thread::sleep_for(150ms);
                json found = json::array();
                int line = 0;
                std::size_t begin = 0;
                for (std::size_t i = 0; i < text.size(); ++i) {
                    if (text[i] == '\n') { ++line; begin = i + 1; }
                    if (text.compare(i, 3, "bad") != 0) continue;
                    int at = 0;
                    for (std::size_t k = begin; k < i; ++k) {
                        const auto u = static_cast<unsigned char>(text[k]);
                        at += mode != "utf16" ? 1 : (u & 0xC0) == 0x80 ? 0 : u >= 0xF0 ? 2 : 1;
                    }
                    found.push_back({{"severity", 1}, {"message", "This is bad"},
                                     {"range", {{"start", {{"line", line}, {"character", at}}}, {"end", {{"line", line}, {"character", at + 3}}}}}});
                }
                json p = {{"uri", d["uri"]}, {"version", d["version"]}, {"diagnostics", found}};
                if (mode == "bare") p.erase("version");
                put({{"jsonrpc", "2.0"}, {"method", "textDocument/publishDiagnostics"}, {"params", p}});
            } else if (method.empty()) {   // what we asked
                if (m.value("id", "") != "q1" || m["result"] != json::array({nullptr, nullptr})) ++wrong;
                put({{"jsonrpc", "2.0"}, {"id", "q2"}, {"method", "no/such"}});
                if (m.contains("error") && wrong == 1) return 0;   // the second answer: a refusal, as it should be
            } else if (m.contains("id"))
                put({{"jsonrpc", "2.0"}, {"id", m["id"]}, {"error", {{"code", -32601}, {"message", "no"}}}});
        }
        if (in.broken()) return 1;
    }
}

namespace {

// Something running, and what it has said so far.
struct Watched {
    std::mutex lock;
    std::condition_variable rung;
    int news = 0;
    std::unique_ptr<core::Lsp> lsp;

    Watched(core::Command c, std::chrono::milliseconds patience) {
        lsp = std::make_unique<core::Lsp>(std::move(c), "/tmp", [this] {
            const std::lock_guard hold(lock);
            ++news;
            rung.notify_all();
        }, patience);
    }
    static core::Command fake(const std::string& mode) {
        core::Command c;
        c.args = {"/proc/" + std::to_string(::getpid()) + "/exe", "--server", mode};
        return c;
    }
    explicit Watched(const std::string& mode, std::chrono::milliseconds patience = 10s) : Watched(fake(mode), patience) {}

    // Until one about this version comes, or it has ended.
    std::optional<core::Lsp::Found> about(int version, std::chrono::milliseconds most = 10s) {
        const auto until = Clock::now() + most;
        while (Clock::now() < until) {
            for (auto& f : lsp->found()) if (f.version == version) return std::move(f);
            if (lsp->ended()) return std::nullopt;
            std::unique_lock hold(lock);
            const int had = news;
            rung.wait_until(hold, std::min(until, Clock::now() + 50ms), [&] { return news != had; });
        }
        return std::nullopt;
    }
    std::optional<core::Lsp::Ended> end(std::chrono::milliseconds most = 10s) {
        for (const auto until = Clock::now() + most; Clock::now() < until && !lsp->ended();) std::this_thread::sleep_for(5ms);
        return lsp->ended();
    }
};

std::string told(const std::vector<core::Fault>& faults) {
    std::string out;
    for (const auto& f : faults)
        out += (f.severity == core::Severity::Error ? "E" : f.severity == core::Severity::Warning ? "W" : "N") + std::to_string(f.line) + ":" +
               std::to_string(f.from) + "-" + std::to_string(f.to) + " ";
    return out;
}

void test_frames() {
    core::Frames f;
    const std::string two = core::frame("{\"a\":1}") + core::frame("é");
    std::vector<std::string> got;
    for (const char c : two) {   // a byte at a time
        f.feed({&c, 1});
        while (auto m = f.next()) got.push_back(*m);
    }
    check("frames: cut anywhere", got == std::vector<std::string>{"{\"a\":1}", "é"} && !f.broken());
    f.feed(two + two);
    int n = 0;
    while (f.next()) ++n;
    check("frames: several at once", n == 4 && !f.next() && !f.broken());
    f.feed("Content-Type: x\r\ncontent-length:  2 \r\n\r\nok");
    check("frames: other lines and other cases", f.next() == "ok");
    f.feed(core::frame(""));
    check("frames: an empty one is one", f.next() == "");
    for (const std::string bad : {"Hello\r\n\r\n", "Content-Length: -1\r\n\r\n", "Content-Length: 12x\r\n\r\n", "Content-Length: 99999999999\r\n\r\n",
                                  "Content-Length: 99999999999999999999999\r\n\r\n", "Content-Length:\r\n\r\n"}) {
        core::Frames b;
        b.feed(bad);
        check("frames: nonsense is found out: " + bad.substr(0, bad.find('\r')), !b.next() && b.broken());
    }
    core::Frames endless;
    endless.feed(std::string(10000, 'x'));
    check("frames: and so is a head without an end", !endless.next() && endless.broken());
}

void test_places() {
    for (const std::string p : {"/home/s/a b.cpp", "/x/é#?%41.h", "/a/\xff\xfe.c"})
        check("uri: there and back", core::path_in(core::file_uri(p)) == p, core::file_uri(p));
    check("uri: plain ASCII", core::file_uri("/x/é b") == "file:///x/%C3%A9%20b", core::file_uri("/x/é b"));
    check("uri: another's way of writing it", core::path_in("file://localhost/a%2fb%") == "/a/b%" && core::path_in("untitled:1").empty() && core::path_in("file://").empty());

    using U = core::Units;
    const auto at = [](const std::string& text, U u, int l1, int c1, int l2, int c2, int severity = 1) {
        const json d = json::array({{{"message", "m"}, {"severity", severity},
                                     {"range", {{"start", {{"line", l1}, {"character", c1}}}, {"end", {{"line", l2}, {"character", c2}}}}}}});
        return told(core::faults_in(d.dump(), text, u));
    };
    const std::string t = "é😀 bad\nx\n";   // characters: é 0, the face 1, space 2, b 3
    check("place: in bytes", at(t, U::Utf8, 0, 7, 0, 10) == "E1:3-6 ", at(t, U::Utf8, 0, 7, 0, 10));
    check("place: in UTF-16", at(t, U::Utf16, 0, 4, 0, 7) == "E1:3-6 ", at(t, U::Utf16, 0, 4, 0, 7));
    check("place: in characters", at(t, U::Utf32, 0, 3, 0, 6) == "E1:3-6 ");
    check("place: another line, a warning, a note", at(t, U::Utf8, 1, 0, 1, 1, 2) == "W2:7-8 " && at(t, U::Utf8, 1, 0, 1, 1, 3) == "N2:7-8 ");
    check("place: nothing long is given a character", at(t, U::Utf32, 0, 3, 0, 3) == "E1:3-4 " && at(t, U::Utf32, 0, 6, 0, 6) == "E1:5-6 ", at(t, U::Utf32, 0, 6, 0, 6));
    check("place: on an empty line, too", at("a\n\nb", U::Utf8, 1, 0, 1, 0) == "E2:2-3 " && at("a\n", U::Utf8, 1, 0, 1, 0) == "E2:1-2 " && at("", U::Utf8, 0, 0, 0, 0).empty());
    check("place: never outside the text", at(t, U::Utf8, 99, 5, 200, 1) == "E3:8-9 " && at(t, U::Utf8, 0, 999, 0, 9999) == "E1:5-6 " && at(t, U::Utf8, 1, 0, 0, 0) == "E2:7-8 " &&
                                               at(t, U::Utf8, -5, -5, -1, -1) == "E1:0-1 ", at(t, U::Utf8, 99, 5, 200, 1));

    for (const std::string odd : {"", "null", "{}", "[1, null, \"x\", []]", "[{\"message\": 5}]", "[{\"message\": \"\"}]", "[{\"range\": {}}]", "{\"a\""})
        check("faults: not what it should be is nothing: " + odd, core::faults_in(odd, "text", U::Utf8).empty());
    const auto bare = core::faults_in("[{\"message\": \"x\", \"range\": [1], \"severity\": \"high\", \"code\": 12}]", "text", U::Utf8);
    check("faults: only the words is enough", told(bare) == "E1:0-1 " && bare[0].code == "12", told(bare));
    const auto promise = core::faults_in("[{\"message\": \"no 'x'; did you mean 'y'? (fix available)\\nmore\"}]", "text", U::Utf8);
    check("faults: no word of a fix that can't be had", promise.size() == 1 && promise[0].message == "no 'x'; did you mean 'y'?\nmore", promise.empty() ? "" : promise[0].message);
    json many = json::array();
    for (int i = 0; i < 3000; ++i) many.push_back({{"message", "m"}, {"severity", i == 2999 ? 1 : 2}, {"range", {{"start", {{"line", i}, {"character", 0}}}, {"end", {{"line", i}, {"character", 1}}}}}});
    std::string lines;
    for (int i = 0; i < 3000; ++i) lines += "x\n";
    const auto kept = core::faults_in(many.dump(), lines, U::Utf8);
    check("faults: not more than anybody reads, and no error left out", kept.size() == 500 && kept.back().severity == core::Severity::Error && kept.back().line == 3000);
    check("faults: an unused header is only noted",
          told(core::faults_in("[{\"message\": \"x\", \"severity\": 2, \"code\": \"unused-includes\"}]", "text", U::Utf8)) == "N1:0-1 ");
}

void test_servers(const fs::path& dir) {
    check("servers: C++ has one, plain text hasn't", core::server_for("cpp") && core::server_for("cpphdr") && !core::server_for("") && !core::server_for("markdown"));
    std::string odd;
    for (const auto& s : core::servers()) if (s.fedora.empty() || s.debian.empty() || s.arch.empty() || s.program.empty()) odd += s.id;
    check("servers: each says what installs it", odd.empty(), odd);

    const auto spill = [](const fs::path& p) { fs::create_directories(p.parent_path()); std::ofstream(p) << "[]"; };
    const std::string file = dir / "p/src/deep/a.cpp";
    fs::create_directories(dir / "p/src/deep");
    check("flags: none", core::flags_file(file).empty() && core::flags_file("").empty(), core::flags_file(file));
    spill(dir / "p/build/compile_commands.json");
    check("flags: in a build folder above", core::flags_file(file) == dir / "p/build/compile_commands.json");
    spill(dir / "p/src/compile_flags.txt");
    check("flags: the nearest", core::flags_file(file) == dir / "p/src/compile_flags.txt");
    const auto& clangd = *core::server_for("cpp");
    check("flags: a guess is C++23, and only for C++", core::guessed_command(clangd, "cpp", file).at(1) == "-std=c++2b" && core::guessed_command(clangd, "c", file).empty());
    std::vector<core::Fault> faults(1);
    const bool other = core::guess_failed(faults);
    faults[0].code = "pp_file_not_found";
    check("flags: a header that isn't found spoils the guess", core::guess_failed(faults) && !other && !core::guess_failed({}));

    core::Falls falls;
    const auto t = Clock::now();
    const auto a = falls.fell(t), b = falls.fell(t + 1s), c = falls.fell(t + 10s), d = falls.fell(t + 30s);
    check("falls: later each time, then no more", a && b && c && !d && *a < *b && *b < *c);
    check("falls: an old one is forgotten", falls.fell(t + 10min).has_value());
    falls.forget();
    check("falls: and all, when asked to", falls.fell(t + 10min) == a);
}

void test_talk() {
    {
        Watched w("well");
        w.lsp->show("/tmp/é x.cpp", "cpp", 1, "ok\nis bad\n");
        const auto f = w.about(1);
        check("server: finds it, in a file with an odd name", f && f->path == "/tmp/é x.cpp" && told(f->faults) == "E2:6-9 ", f ? told(f->faults) : "nothing");
        w.lsp->show("/tmp/é x.cpp", "cpp", 2, "fine\n");
        const auto g = w.about(2);
        check("server: and that it was put right", g && g->faults.empty());
        w.lsp->show("/tmp/b.cpp", "cpp", 3, "bad");
        w.lsp->hide("/tmp/b.cpp");
        w.lsp->show("/tmp/b.cpp", "cpp", 4, "bad bad");
        const auto h = w.about(4);
        check("server: closed and opened again", h && h->faults.size() == 2);
        w.lsp->hide("/tmp/b.cpp");
        w.lsp->hide("/tmp/never.cpp");
        w.lsp->look_again();
        w.lsp->show("/tmp/é x.cpp", "cpp", 5, "\xff bad");   // not UTF-8: a pane never gives this
        check("server: and goes on", w.about(5) && !w.lsp->ended());
    }
    {
        Watched w("utf16");
        w.lsp->show("/tmp/a.cpp", "cpp", 1, "😀 bad");
        const auto f = w.about(1);
        check("server: one that counts in UTF-16", f && told(f->faults) == "E1:2-5 ", f ? told(f->faults) : "nothing");
        Watched b("bare");
        b.lsp->show("/tmp/a.cpp", "cpp", 9, "bad");
        check("server: one that doesn't say of which text", b.about(9).has_value());
        Watched q("asks");
        const auto e = q.end();
        check("server: its own questions are answered", e && e->how == core::Talk::End::Gone, e ? e->why : "still there");
    }
    {   // Slow: a fast typist, and only the last text matters
        Watched w("slow");
        const std::string big(200'000, 'x');
        const auto t = Clock::now();
        for (int i = 1; i <= 200; ++i) w.lsp->show("/tmp/a.cpp", "cpp", i, big + (i == 200 ? "bad" : ""));
        const auto took = Clock::now() - t;
        const auto f = w.about(200);
        const auto all = Clock::now() - t;
        check("slow: typing never waits", took < 500ms, std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()) + " ms for 200 texts");
        check("slow: texts it had no time for are skipped", f && f->faults.size() == 1 && all < 8s, std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(all).count()) + " ms");
    }
    for (const std::string mode : {"deaf", "mute"}) {
        Watched w(mode, 400ms);
        const std::string big(3'000'000, 'x');   // more than a pipe holds
        const auto t = Clock::now();
        for (int i = 1; i <= 20; ++i) w.lsp->show("/tmp/a.cpp", "cpp", i, big);
        const auto took = Clock::now() - t;
        const auto e = w.end();
        check("wedged (" + mode + "): typing never waits", took < 1s);
        check("wedged (" + mode + "): it is found out and stopped", e && e->how == core::Talk::End::Wedged, e ? e->why : "still there");
        w.lsp->show("/tmp/a.cpp", "cpp", 21, "x");   // nobody there
    }
    {
        Watched w("well", 400ms);
        w.lsp->show("/tmp/a.cpp", "cpp", 1, "bad");
        const bool answered = w.about(1).has_value();
        std::this_thread::sleep_for(900ms);
        check("idle: owing nothing is not wedged", answered && !w.lsp->ended());
        w.lsp->show("/tmp/a.cpp", "cpp", 2, "crash");
        const auto e = w.end();
        check("crash: is said", e && e->how == core::Talk::End::Gone && e->why.find("crashed") != std::string::npos, e ? e->why : "still there");
    }
    {
        Watched w("rubbish");
        const auto e = w.end();
        check("rubbish: is stopped", e && e->how == core::Talk::End::Rubbish);
        core::Command none;
        none.args = {"/no/such/server"};
        Watched n(std::move(none), 1s);
        const auto g = n.end();
        check("not there: is said", g && g->how == core::Talk::End::NotStarted && !g->why.empty(), g ? g->why : "");
        core::Command noisy;
        noisy.args = {"/bin/sh", "-c", "echo out of luck >&2; exit 3"};
        Watched s(std::move(noisy), 5s);
        const auto h = s.end();
        check("gone: with its last words", h && h->how == core::Talk::End::Gone && h->why.ends_with("\nout of luck"), h ? h->why : "");
    }
    {   // One that will not go, and what it started
        core::Command stubborn;
        stubborn.args = {"/bin/sh", "-c", "trap '' TERM; sleep 987 & while :; do sleep 0.05; done"};
        const auto t = Clock::now();
        { Watched w(std::move(stubborn), 60s); std::this_thread::sleep_for(100ms); }
        const auto took = Clock::now() - t;
        const auto left = core::run({{"/bin/sh", "-c", "ps ax -o stat,args 2>/dev/null | grep -v '^Z' | grep -c '[s]leep 987'"}});
        check("leaving: doesn't wait long, and leaves nothing running", took < 1500ms && left.out == "0\n", left.out);
    }
}

void test_clangd(const fs::path& dir) {
    const auto& s = *core::server_for("cpp");
    const std::string program = core::find_program(s.program);
    if (program.empty()) { skip("clangd: the real one", "it isn't installed"); return; }
    core::Command c;
    c.args = {program};
    c.args.insert(c.args.end(), s.args.begin(), s.args.end());
    const std::string file = (dir / "c/one é.cpp").string();
    fs::create_directories(dir / "c");
    const auto spill = [](const fs::path& p, const std::string& t) { std::ofstream(p, std::ios::binary) << t; };
    spill(dir / "c/part.hpp", "int part();\n");
    spill(file, "old\n");
    Watched w(std::move(c), 20s);
    const auto guess = core::guessed_command(s, "cpp", file);

    const std::string good = "#include <string>\n#include \"part.hpp\"\nstatic_assert(__cplusplus > 202002L); std::string s(part(), 'x');\n";
    w.lsp->show(file, "cpp", 1, good, guess);
    const auto a = w.about(1, 60s);
    check("clangd: C++23 and nothing wrong", a && a->faults.empty(), a ? told(a->faults) + (a->faults.empty() ? "" : a->faults[0].message) : "nothing came");
    w.lsp->show(file, "cpp", 2, good + "int é = zork;\n");
    const auto b = w.about(2, 60s);
    const int at = static_cast<int>(good.size()) + 8;
    check("clangd: an error, to the letter", b && b->faults.size() == 1 && b->faults[0].from == at && b->faults[0].to == at + 4 && b->faults[0].line == 4 &&
                                                 b->faults[0].severity == core::Severity::Error, b ? told(b->faults) : "nothing came");
    // A header changed on the disk: told to look again, it does, though nothing was typed.
    spill(dir / "c/part.hpp", "int part(int);\n");
    fs::last_write_time(dir / "c/part.hpp", fs::file_time_type::clock::now() + 5s);
    w.lsp->look_again();
    const auto d = w.about(2, 60s);
    check("clangd: a header that changed", d && d->faults.size() == 2, d ? told(d->faults) : "nothing came");
    w.lsp->show(file, "cpp", 3, "#include \"nowhere.hpp\"\nWidget w;\n");
    const auto e = w.about(3, 60s);
    check("clangd: a header that isn't there spoils the guess", e && core::guess_failed(e->faults));
    std::error_code ec;
    check("clangd: writes nothing beside the code", !fs::exists(dir / "c/.cache", ec) && !fs::exists(dir / ".cache", ec));
}

}  // namespace

void test_help() {
    const auto dir = fs::canonical(fs::temp_directory_path()) / ("naomi-help-" + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    test_frames();
    test_places();
    test_servers(dir);
    test_talk();
    test_clangd(dir);
    fs::remove_all(dir);
}
