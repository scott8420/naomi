#include "core/Proc.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <thread>

#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace fs = std::filesystem;

namespace naomi::core {

namespace {

struct Fd {
    int n = -1;
    Fd() = default;
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    ~Fd() { shut(); }
    void shut() { if (n >= 0) ::close(n); n = -1; }
};

// Its stdin is a file in memory, not a pipe: nothing to feed while reading what
// it says, and no SIGPIPE if it leaves without reading.
bool fill(Fd& fd, const std::string& text) {
    fd.n = ::memfd_create("naomi-stdin", MFD_CLOEXEC);
    if (fd.n < 0) return false;
    for (std::size_t at = 0; at < text.size();) {
        const auto n = ::write(fd.n, text.data() + at, text.size() - at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        at += static_cast<std::size_t>(n);
    }
    return ::lseek(fd.n, 0, SEEK_SET) == 0;
}

std::vector<char*> pointers(std::vector<std::string>& v) {
    std::vector<char*> out;
    for (auto& s : v) out.push_back(s.data());
    out.push_back(nullptr);
    return out;
}

}  // namespace

Ran run(const Command& c, const std::function<bool()>& stop) {
    using Clock = std::chrono::steady_clock;
    Ran r;
    const auto failed = [&](int e) {
        r.why = (c.args.empty() ? std::string("Nothing") : fs::path(c.args.front()).filename().string()) +
                " could not be started: " + std::strerror(e) + ".";
        return r;
    };
    if (c.args.empty()) return failed(EINVAL);

    Fd in, out_read, out_write, err_read, err_write;
    if (!fill(in, c.input)) return failed(errno);
    const auto make_pipe = [](Fd& a, Fd& b) {
        int p[2];
        if (::pipe2(p, O_CLOEXEC) != 0) return false;
        a.n = p[0];
        b.n = p[1];
        return true;
    };
    if (!make_pipe(out_read, out_write) || !make_pipe(err_read, err_write)) return failed(errno);

    std::map<std::string, std::string> vars;
    for (char** e = environ; e && *e; ++e) {
        const std::string s = *e;
        const auto eq = s.find('=');
        if (eq != std::string::npos) vars[s.substr(0, eq)] = s.substr(eq + 1);
    }
    for (const auto& k : c.without) vars.erase(k);
    for (const auto& [k, v] : c.env) vars[k] = v;
    std::vector<std::string> env, args = c.args;
    for (const auto& [k, v] : vars) env.push_back(k + "=" + v);

    posix_spawn_file_actions_t files;
    posix_spawnattr_t attr;
    posix_spawn_file_actions_init(&files);
    posix_spawnattr_init(&attr);
    posix_spawn_file_actions_adddup2(&files, in.n, 0);
    posix_spawn_file_actions_adddup2(&files, out_write.n, 1);
    posix_spawn_file_actions_adddup2(&files, c.on_output ? out_write.n : err_write.n, 2);
    if (!c.folder.empty()) posix_spawn_file_actions_addchdir_np(&files, c.folder.c_str());
    // A session of its own: a group, so that what it starts can be stopped with it,
    // and no terminal.
    sigset_t none, pipe;
    sigemptyset(&none);
    sigemptyset(&pipe);
    sigaddset(&pipe, SIGPIPE);
    posix_spawnattr_setsigmask(&attr, &none);
    posix_spawnattr_setsigdefault(&attr, &pipe);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);

    pid_t pid = 0;
    const int e = ::posix_spawnp(&pid, args.front().c_str(), &files, &attr, pointers(args).data(), pointers(env).data());
    posix_spawn_file_actions_destroy(&files);
    posix_spawnattr_destroy(&attr);
    if (e != 0) return failed(e);
    in.shut();
    out_write.shut();
    err_write.shut();

    const std::string name = fs::path(args.front()).filename().string();
    const auto end_by = Clock::now() + c.timeout;
    int  status = 0;
    bool gone = false;
    const auto reap = [&](bool wait) {
        pid_t w;
        do w = ::waitpid(pid, &status, wait ? 0 : WNOHANG); while (w < 0 && errno == EINTR);
        gone = w != 0;
        return gone;
    };
    const auto drain = [&](Fd& fd, std::string& to) {   // what there is, once
        char buf[65536];
        const auto n = ::read(fd.n, buf, sizeof buf);
        if (n > 0 && c.on_output) c.on_output({buf, static_cast<std::size_t>(n)});
        else if (n > 0) to.append(buf, static_cast<std::size_t>(n));
        else if (n == 0 || (errno != EINTR && errno != EAGAIN)) fd.shut();
    };
    const auto listen = [&](int wait) {   // to both; false if neither had anything
        pollfd p[2] = {{out_read.n, POLLIN, 0}, {err_read.n, POLLIN, 0}};   // -1 is skipped
        const bool ready = ::poll(p, 2, wait) > 0;
        if (ready && p[0].revents) drain(out_read, r.out);
        if (ready && p[1].revents) drain(err_read, r.err);
        return ready;
    };
    const auto kill_it = [&](Ran::End how, const std::string& why) {
        if (c.grace.count() > 0) {
            ::kill(-pid, SIGTERM);
            for (const auto until = Clock::now() + c.grace; Clock::now() < until;) {
                if (!gone) reap(false);
                if (gone && ::kill(-pid, 0) != 0) break;   // the whole group has
                if (!listen(20) || (out_read.n < 0 && err_read.n < 0)) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            for (int i = 0; i < 100 && listen(0); ++i) {}   // its last words
        }
        ::kill(-pid, SIGKILL);
        if (!gone) reap(true);
        r.end = how;
        r.why = why;
        return r;
    };

    // Until it has gone and there is no more to read. Something it left running
    // may hold the pipes open for ever: that is not waited for.
    for (;;) {
        const bool open = out_read.n >= 0 || err_read.n >= 0;
        const bool heard = listen(gone ? 0 : open ? 50 : 2);
        if (r.out.size() + r.err.size() > c.max_output) return kill_it(Ran::End::TooMuch, name + " wrote far too much, so it was stopped.");
        if (gone && !heard) break;
        if (stop && stop()) return kill_it(Ran::End::Stopped, name + " was stopped.");
        if (c.timeout.count() > 0 && Clock::now() >= end_by) {
            const auto s = std::chrono::duration_cast<std::chrono::seconds>(c.timeout).count();
            return kill_it(Ran::End::TimedOut, name + " took more than " + std::to_string(s) + (s == 1 ? " second" : " seconds") + ", so it was stopped.");
        }
        if (!gone) reap(false);
    }
    if (WIFEXITED(status)) {
        r.end = Ran::End::Exited;
        r.code = WEXITSTATUS(status);
    } else {
        r.end = Ran::End::Killed;
        r.why = name + " crashed" + (WIFSIGNALED(status) ? std::string(" (") + ::strsignal(WTERMSIG(status)) + ")." : ".");
    }
    return r;
}

int launch(const std::vector<std::string>& given, std::string& why) {
    if (given.empty()) { why = "There is nothing to start."; return 0; }
    auto args = given;
    posix_spawn_file_actions_t files;
    posix_spawnattr_t attr;
    posix_spawn_file_actions_init(&files);
    posix_spawnattr_init(&attr);
    posix_spawn_file_actions_addopen(&files, 0, "/dev/null", O_RDONLY, 0);
    sigset_t none;
    sigemptyset(&none);
    posix_spawnattr_setsigmask(&attr, &none);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGMASK);   // not ended with our terminal either
    pid_t pid = 0;
    const int e = ::posix_spawnp(&pid, args.front().c_str(), &files, &attr, pointers(args).data(), environ);
    posix_spawn_file_actions_destroy(&files);
    posix_spawnattr_destroy(&attr);
    if (e == 0) return pid;
    why = fs::path(args.front()).filename().string() + " could not be started: " + std::strerror(e) + ".";
    return 0;
}

std::string find_program(const std::string& name) {
    std::vector<fs::path> folders;
    const char* path = std::getenv("PATH");
    for (std::string rest = path ? path : "/usr/local/bin:/usr/bin:/bin"; !rest.empty();) {
        const auto colon = rest.find(':');
        folders.emplace_back(rest.substr(0, colon));
        rest = colon == std::string::npos ? "" : rest.substr(colon + 1);
    }
    if (const char* home = std::getenv("HOME"); home && *home)
        for (const char* below : {".local/bin", "go/bin", ".cargo/bin"}) folders.push_back(fs::path(home) / below);
    for (const auto& f : folders) {
        if (!f.is_absolute()) continue;   // "" and "." would run whatever the project has lying about
        const auto file = f / name;
        std::error_code ec;
        if (fs::is_regular_file(file, ec) && ::access(file.c_str(), X_OK) == 0) return file.string();
    }
    return {};
}

}  // namespace naomi::core
