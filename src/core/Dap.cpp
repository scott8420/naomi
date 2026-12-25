#include "core/Dap.hpp"
#include "DapLook.hpp"
#include "LspJson.hpp"
#include "core/Rpc.hpp"

#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <set>
#include <string_view>

namespace fs = std::filesystem;

namespace naomi::core {

namespace {
using Clock = std::chrono::steady_clock;
constexpr int kMostFrames = 200;             // a stack deeper than that is one that never ends
constexpr std::chrono::milliseconds kToEnd{3000};

int number_in(const std::string& s) {        // "17", or 0
    int n = 0;
    for (const char c : s) {
        if (c < '0' || c > '9' || n > 100000) return 0;
        n = n * 10 + (c - '0');
    }
    return n;
}
}  // namespace

Command gdb_command(const std::string& gdb, const std::string& tty) {
    // -iex: before the user's own .gdbinit, which has the last word. gdb would else
    // look for libc's sources on the web.
    Command c{{gdb, "-q", "-iex", "set debuginfod enabled off", "-i", "dap"}};
    if (!tty.empty()) c.args.push_back("--tty=" + tty);
    return c;
}

std::string signal_words(int signal) {
    if (signal <= 0) return "a signal";
    const char* name = ::sigabbrev_np(signal);
    const char* words = ::sigdescr_np(signal);
    if (!name) return "signal " + std::to_string(signal);
    return std::string("SIG") + name + (words ? std::string(" (") + words + ")" : "");
}

std::string short_call(const std::string& name) {
    std::string out;
    int deep = 0;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (deep == 0 && name.compare(i, 8, "operator") == 0) return out + name.substr(i);   // operator<, operator->
        if (c == '<' && (deep > 0 || (!out.empty() && out.back() != ':'))) ++deep;           // but "main()::<lambda(int)>"
        else if (c == '>' && deep > 0) --deep;
        else if (deep == 0) out += c;
    }
    return deep == 0 && !out.empty() ? out : name;
}

std::string typed_for_gdb(const std::string& path, int major) {
    if (major >= 16) return path;
    std::string out;
    for (const char c : path) {
        if (std::isspace(static_cast<unsigned char>(c)) || c == '\\' || c == '\'' || c == '"') out += '\\';
        out += c;
    }
    return out;
}

struct Dap::Inside {
    Program                   program;
    std::function<void()>     news;
    std::chrono::milliseconds patience;

    mutable std::mutex        lock;          // guards from here
    Now                       out;           // what now() gives
    Stops                     wanted;
    std::set<std::string>     due;           // paths whose lines gdb hasn't been told
    std::optional<Step>       step;
    bool                      pause = false, ending = false;
    std::optional<Clock::time_point> told_to_end;
    Look                      want;          // to be shown
    bool                      look_due = false;     // to here

    // The thread's own
    struct Asked { std::string command; std::string path{}; std::vector<int> lines{}; };
    Frames                    frames;
    bool                      begun = false, ready = false, over = false, bye = false;
    long long                 seq = 0;
    std::map<long long, Asked> asked;
    std::map<long long, std::pair<std::string, int>> ids;   // gdb's numbers of the lines
    long long                 thread = 1;
    int                       major = 0;     // of gdb's version
    pid_t                     pid = 0;       // the program, if gdb says
    bool                      halted = false;    // we have asked it to pause
    std::string               reason;        // of a stop, until its stack is here
    int                       signal = 0;
    bool                      looking = false;   // it has stopped, and is asked where
    std::optional<int>        code;
    std::vector<long long>    frame_ids;     // gdb's numbers of the stack's
    long long                 look_asked = 0;       // the last one: an answer to another is late
    std::string               look_where;    // and in which call
    std::map<std::string, SeenVars> seen, before;   // by call: the values at this stop, and at the last
    std::string               said;          // gdb's last words
    std::string               replies;       // what is to be sent, made while reading
    Clock::time_point         since = Clock::now();

    std::unique_ptr<Talk>     talk;          // after all that its thread uses: gone first

    void ask(std::string& to, const std::string& command, json args, std::string path = {}, std::vector<int> lines = {}) {
        asked[++seq] = {command, std::move(path), std::move(lines)};
        to += frame(dumped({{"seq", seq}, {"type", "request"}, {"command", command}, {"arguments", std::move(args)}}));
    }
    void look_up(std::string& to, const std::string& what) {   // one of gdb's own variables
        ask(to, "evaluate", {{"expression", "output " + what}, {"context", "repl"}}, what);
    }
    void tell_stops(std::string& to, const std::set<std::string>& paths, const Stops& all);
    std::string more();
    bool heard(std::string_view bytes);
    void answer(const json& m);
    void event(const std::string& what, const json& body);
    void set_stops(const json& m, const Asked& a);
    void bind(const json& b, const std::pair<std::string, int>& key);
    void here(const json& m);
    void ask_look(std::string& to);
    void looked(const json& m);
    void running();
    void ended(int by_signal, const std::string& trouble);
};

void Dap::Inside::tell_stops(std::string& to, const std::set<std::string>& paths, const Stops& all) {
    for (const auto& path : paths) {
        const auto it = all.find(path);
        const auto lines = it == all.end() ? std::vector<int>{} : it->second;
        json list = json::array();
        for (const int l : lines) list.push_back({{"line", l}});
        ask(to, "setBreakpoints", {{"source", {{"path", path}}}, {"breakpoints", std::move(list)}}, path, lines);
    }
}

std::string Dap::Inside::more() {
    std::string to = std::exchange(replies, {});
    if (!begun) {
        begun = true;
        ask(to, "initialize", {{"clientID", "naomi"}, {"clientName", "Naomi"}, {"adapterID", "gdb"}, {"pathFormat", "path"}, {"linesStartAt1", true}, {"columnsStartAt1", true}});
    }
    if (over) {   // the program is gone: gdb can go
        if (!std::exchange(bye, true)) ask(to, "disconnect", {{"terminateDebuggee", true}});
        return to;
    }
    if (!ready) return to;
    std::set<std::string> paths;
    Stops all;
    std::optional<Step> go;
    bool halt = false, end = false, still = false, show = false;
    {
        const std::lock_guard hold(lock);
        still = out.state == State::Stopped;
        paths.swap(due);
        all = wanted;
        go = std::exchange(step, std::nullopt);
        halt = std::exchange(pause, false);
        end = std::exchange(ending, false);
        if (still && !go) show = std::exchange(look_due, false);
    }
    tell_stops(to, paths, all);
    if (show) ask_look(to);
    if (go) {
        const json args = {{"threadId", thread}};
        ask(to, *go == Step::Go ? "continue" : *go == Step::Over ? "next" : *go == Step::In ? "stepIn" : "stepOut", args);
    }
    // gdb 15 is deaf from the start of the program to its first stop. What it would do, then.
    const bool deaf = major == 15 && pid > 0 && !still;
    if (halt) {
        halted = true;
        if (deaf) ::kill(pid, SIGINT);
        else ask(to, "pause", {{"threadId", thread}});
    }
    if (end) {
        if (deaf) ::kill(pid, SIGKILL);
        else ask(to, "terminate", json::object());
    }
    return to;
}

bool Dap::Inside::heard(std::string_view bytes) {
    frames.feed(bytes);
    while (const auto body = frames.next()) {
        const auto m = json::parse(*body, nullptr, false);
        if (!m.is_object()) continue;
        const std::string type = words(m, "type");
        if (type == "response") answer(m);
        else if (type == "event") event(words(m, "event"), part(m, "body"));
    }
    return !frames.broken();
}

void Dap::Inside::answer(const json& m) {
    const auto it = asked.find(number(m, "request_seq", -1));
    if (it == asked.end()) return;
    const Asked a = std::move(it->second);
    asked.erase(it);
    const bool ok = part(m, "success") == json(true);
    if (a.command == "initialize") {
        ask(replies, "evaluate", {{"expression", look_setup()}, {"context", "repl"}}, "setup");
        look_up(replies, "$_gdb_major");
    } else if (a.command == "evaluate" && a.path == "look") {
        if (look_asked == number(m, "request_seq", -1)) looked(m);
    } else if (a.command == "evaluate") {
        const int n = ok ? number_in(words(part(m, "body"), "result")) : 0;
        if (a.path == "$_gdb_major") {
            major = n;
            // First where to stop, then the program: gdb 15 runs it at `launch`, the
            // others at `configurationDone`. None of them needs to be waited for.
            std::set<std::string> paths;
            Stops all;
            {
                const std::lock_guard hold(lock);
                due.clear();
                all = wanted;
            }
            for (const auto& [path, lines] : all) paths.insert(path);
            tell_stops(replies, paths, all);
            json env = json::object();
            for (const auto& v : program.env)
                if (const auto eq = v.find('='); eq != std::string::npos && eq > 0) env[v.substr(0, eq)] = v.substr(eq + 1);
            ask(replies, "launch", {{"program", typed_for_gdb(program.args.front(), n)}, {"args", std::vector<std::string>(program.args.begin() + 1, program.args.end())},
                                    {"cwd", program.folder}, {"env", std::move(env)}});
            ask(replies, "configurationDone", json::object());
            ready = true;
        } else if (a.path == "$_siginfo.si_signo") {
            const bool ours = std::exchange(halted, false) && n == SIGINT;
            signal = ours ? 0 : n;
            reason = ours ? "pause" : "signal";
            ask(replies, "stackTrace", {{"threadId", thread}, {"startFrame", 0}, {"levels", kMostFrames}});
        } else if (a.path == "$_exitsignal") ended(n, "");
    } else if (a.command == "setBreakpoints") set_stops(m, a);
    else if (a.command == "stackTrace") here(m);
    else if (!ok && a.command == "launch") ended(0, "gdb could not start it: " + words(m, "message"));
    else if (!ok && (a.command == "continue" || a.command == "next" || a.command == "stepIn" || a.command == "stepOut")) {
        // It stands where it stood ("finish" has nowhere to go from main).
        {
            const std::lock_guard hold(lock);
            if (out.state != State::Running || looking) return;
            out.state = State::Stopped;
            out.reason = "refused";
            ++out.stops;
        }
        news();
    }
}

void Dap::Inside::bind(const json& b, const std::pair<std::string, int>& key) {   // with the lock
    auto& to = out.bound[key];
    to.known = part(b, "verified") == json(true);
    // gdb 14 says yes to everything until it has read the program. A line it does know.
    if (part(b, "line").is_number_integer()) to.line = static_cast<int>(std::clamp(number(b, "line", 0), 0LL, 1LL << 30));
    if (to.line <= 0) { to.known = false; to.line = 0; }
}

void Dap::Inside::set_stops(const json& m, const Asked& a) {
    const auto& list = part(part(m, "body"), "breakpoints");
    {
        const std::lock_guard hold(lock);
        if (part(m, "success") != json(true)) {   // before 16, not while it runs: at the next stop, then
            due.insert(a.path);
            return;
        }
        std::erase_if(ids, [&](const auto& i) { return i.second.first == a.path; });
        std::erase_if(out.bound, [&](const auto& b) { return b.first.first == a.path; });
        for (std::size_t i = 0; list.is_array() && i < list.size() && i < a.lines.size(); ++i) {
            const std::pair key(a.path, a.lines[i]);
            if (const auto id = number(list[i], "id", -1); id >= 0) ids[id] = key;
            bind(list[i], key);
        }
    }
    news();
}

void Dap::Inside::running() {
    {
        const std::lock_guard hold(lock);
        if (out.state == State::Running || out.state == State::Ended) return;
        out.state = State::Running;
        out.frames.clear();
        out.vars.reset();
    }
    news();
}

void Dap::Inside::event(const std::string& what, const json& body) {
    if (what == "process" || what == "continued") {
        if (what == "process" && part(body, "isLocalProcess") == json(true)) pid = static_cast<pid_t>(std::clamp(number(body, "systemProcessId", 0), 0LL, 1LL << 30));
        if (!looking) running();
    }
    else if (what == "thread") { if (!looking && words(body, "reason") == "started") running(); }
    else if (what == "breakpoint") {
        const auto& b = part(body, "breakpoint");
        const auto id = ids.find(number(b, "id", -1));
        if (id == ids.end() || words(body, "reason") == "removed") return;
        {
            const std::lock_guard hold(lock);
            const auto was = out.bound[id->second];
            bind(b, id->second);
            const auto& is = out.bound[id->second];
            if (was.known == is.known && was.line == is.line) return;   // it was only counted
        }
        news();
    } else if (what == "stopped") {
        thread = number(body, "threadId", thread);
        reason = words(body, "reason");
        signal = 0;
        looking = true;
        if (reason == "signal" || reason == "exception") look_up(replies, "$_siginfo.si_signo");   // gdb 14 says the second
        else {
            halted = false;
            ask(replies, "stackTrace", {{"threadId", thread}, {"startFrame", 0}, {"levels", kMostFrames}});
        }
    } else if (what == "exited") {
        code = static_cast<int>(number(body, "exitCode", 0));
        pid = 0;
        looking = false;
        look_up(replies, "$_exitsignal");    // its code would be 0
    } else if (what == "terminated" && !code) ended(0, "");
    else if (what == "output") {
        said += words(body, "output");
        if (said.size() > 4000) said.erase(0, said.size() - 4000);
    }
}

void Dap::Inside::here(const json& m) {
    if (!std::exchange(looking, false)) return;
    std::vector<Frame> stack;
    std::vector<long long> numbers;
    const auto& list = part(part(m, "body"), "stackFrames");
    std::map<std::string, bool> there;
    for (std::size_t i = 0; list.is_array() && i < list.size(); ++i) {
        Frame f{words(list[i], "name"), words(part(list[i], "source"), "path"), static_cast<int>(std::clamp(number(list[i], "line", 0), 0LL, 1LL << 30))};
        if (!f.path.empty()) {
            // Compiled by a relative name: from where it was compiled, if we are lucky.
            if (!f.path.starts_with('/')) f.path = (fs::path(program.folder) / f.path).string();
            f.path = fs::path(f.path).lexically_normal().string();
            const auto [it, fresh] = there.try_emplace(f.path, false);
            std::error_code ec;
            if (fresh) it->second = fs::is_regular_file(f.path, ec);
            if (!it->second || f.line <= 0) f.path.clear();
        }
        if (f.path.empty()) f.line = 0;
        stack.push_back(std::move(f));
        numbers.push_back(number(list[i], "id", -1));
    }
    {
        const std::lock_guard hold(lock);
        if (out.state == State::Ended) return;
        out.state = State::Stopped;
        out.reason = reason;
        out.signal = signal;
        out.frames = std::move(stack);
        const auto known = std::find_if(out.frames.begin(), out.frames.end(), [](const Frame& f) { return !f.path.empty(); });
        out.at = known == out.frames.end() ? 0 : static_cast<int>(known - out.frames.begin());
        out.vars.reset();
        ++out.stops;
        look_due = true;
        // What was seen then is what this is compared with; but not in a call that is over.
        for (auto& [call, values] : seen) before[call] = std::move(values);
        seen.clear();
        std::erase_if(before, [&](const auto& b) { return std::atoi(b.first.c_str()) > static_cast<int>(out.frames.size()); });
    }
    frame_ids = std::move(numbers);
    news();
}

void Dap::Inside::ask_look(std::string& to) {
    Look what;
    int at = 0;
    {
        const std::lock_guard hold(lock);
        what = want;
        at = out.at;
        const auto n = out.frames.size(), i = static_cast<std::size_t>(at);
        look_where = i < n ? std::to_string(n - i) + " " + out.frames[i].name : "";   // from the bottom: it stays, whatever it calls
    }
    json args = {{"expression", look_request(what)}, {"context", "repl"}};
    if (static_cast<std::size_t>(at) < frame_ids.size()) args["frameId"] = frame_ids[static_cast<std::size_t>(at)];
    ask(to, "evaluate", std::move(args), "look");
    look_asked = seq;
}

void Dap::Inside::looked(const json& m) {
    auto rows = part(m, "success") == json(true) ? read_look(words(part(m, "body"), "result")) : std::nullopt;
    if (!rows) rows = {Var{"", "gdb could not read the variables" + (words(m, "message").empty() ? "" : ": " + words(m, "message")), "", "", Var::Kind::Here, 0, true}};
    const auto was = before.find(look_where);
    compare_vars(*rows, was == before.end() ? SeenVars{} : was->second, seen[look_where]);
    {
        const std::lock_guard hold(lock);
        if (out.state != State::Stopped) return;
        out.vars = std::make_shared<const std::vector<Var>>(std::move(*rows));
    }
    news();
}

void Dap::Inside::ended(int by_signal, const std::string& trouble) {
    {
        const std::lock_guard hold(lock);
        if (std::exchange(over, true)) return;
        out.state = State::Ended;
        out.frames.clear();
        out.signal = by_signal;
        if (by_signal == 0) out.code = code;
        out.trouble = trouble;
    }
    news();
}

Dap::Dap(Command gdb, Program program, Stops stops, std::function<void()> news, std::chrono::milliseconds patience) : m(std::make_unique<Inside>()) {
    m->program = std::move(program);
    m->wanted = std::move(stops);
    m->news = std::move(news);
    m->patience = patience;
    auto* in = m.get();
    Talk::Side side;
    side.heard = [in](std::string_view bytes) { return in->heard(bytes); };
    side.more = [in] { return in->more(); };
    side.patience = [in]() -> std::optional<std::chrono::milliseconds> {
        const auto left = [](Clock::time_point from, std::chrono::milliseconds most) { return std::chrono::duration_cast<std::chrono::milliseconds>(from + most - Clock::now()); };
        {
            const std::lock_guard hold(in->lock);
            if (in->told_to_end) return left(*in->told_to_end, std::min(in->patience, kToEnd));
        }
        // Reading a big program may take minutes, and Stop is there for that.
        return in->ready ? std::nullopt : std::optional(left(in->since, in->patience));
    };
    side.ended = [in](Talk::End how, const std::string& why) {
        std::string trouble = why;
        bool told = false;
        {
            const std::lock_guard hold(in->lock);
            told = in->told_to_end.has_value();
        }
        if (told) trouble.clear();           // that was asked for, if not like this
        else if (!in->ready && (how == Talk::End::Gone || how == Talk::End::Rubbish)) trouble = "gdb 14 or later is needed, with Python in it. This one says:\n" + why;
        else if (how == Talk::End::Rubbish && !in->said.empty()) trouble += "\n" + in->said;
        if (in->over) return;
        in->ended(0, trouble);
    };
    m->talk = std::make_unique<Talk>(std::move(gdb), std::move(side));
}

Dap::~Dap() = default;

void Dap::stop_at(Stops stops) {
    {
        const std::lock_guard hold(m->lock);
        for (const auto& [path, lines] : stops) if (const auto it = m->wanted.find(path); it == m->wanted.end() || it->second != lines) m->due.insert(path);
        for (const auto& [path, lines] : m->wanted) if (!stops.contains(path)) m->due.insert(path);
        m->wanted = std::move(stops);
    }
    m->talk->wake();
}

bool Dap::step(Step how) {
    bool nowhere = false;
    {
        const std::lock_guard hold(m->lock);
        if (m->out.state != State::Stopped) return false;
        nowhere = how == Step::Out && m->out.frames.size() < 2;
        if (nowhere) {                       // gdb 15 says yes to this, and then nothing more
            m->out.reason = "refused";
            ++m->out.stops;
        } else {
            m->step = how;
            m->out.state = State::Running;   // at once: a second press is for the next stop
            m->out.reason.clear();
        }
    }
    if (nowhere) m->news();
    else m->talk->wake();
    return true;
}

void Dap::look(Look what) {
    {
        const std::lock_guard hold(m->lock);
        m->want = std::move(what);
        const auto& w = m->want;
        if (m->out.state == State::Stopped && w.stop == m->out.stops && w.frame >= 0 && w.frame < static_cast<int>(m->out.frames.size()) && w.frame != m->out.at) {
            m->out.at = w.frame;
            m->out.vars.reset();
        }
        m->look_due = true;
    }
    m->talk->wake();
}

bool Dap::pause() {
    {
        const std::lock_guard hold(m->lock);
        if (m->out.state != State::Running) return false;
        m->pause = true;
    }
    m->talk->wake();
    return true;
}

void Dap::end() {
    {
        const std::lock_guard hold(m->lock);
        if (m->out.state == State::Ended || m->told_to_end) return;
        m->ending = true;
        m->told_to_end = Clock::now();
    }
    m->talk->wake();
}

Dap::Now Dap::now() const {
    const std::lock_guard hold(m->lock);
    return m->out;
}

}  // namespace naomi::core
