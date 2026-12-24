#include "core/Talk.hpp"
#include "Spawn.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <filesystem>

#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

namespace naomi::core {

namespace {
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
constexpr std::size_t kLastWords = 2000;     // of its stderr
constexpr milliseconds kGrace{500};

// Told to end, given a moment, killed: it and whatever it started. Reaps it.
void end_it(pid_t pid, bool gone) {
    ::kill(-pid, SIGTERM);
    for (const auto until = Clock::now() + kGrace; !gone && Clock::now() < until;) {
        const pid_t w = ::waitpid(pid, nullptr, WNOHANG);
        gone = w == pid || (w < 0 && errno != EINTR);
        if (!gone) std::this_thread::sleep_for(milliseconds(5));
    }
    ::kill(-pid, SIGKILL);
    if (!gone) while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
}
}  // namespace

Talk::Talk(Command c, Side side) : m_command(std::move(c)), m_side(std::move(side)), m_bell(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)) {
    m_thread = std::jthread([this](std::stop_token enough) { live(enough); });
}

Talk::~Talk() {
    m_thread.request_stop();
    wake();
    m_thread.join();
    if (m_bell >= 0) ::close(m_bell);
}

void Talk::wake() {
    const std::uint64_t one = 1;
    [[maybe_unused]] const auto n = ::write(m_bell, &one, sizeof one);   // full is rung, too
}

void Talk::live(std::stop_token enough) {
    // Writing to one that is gone is an error here, not the end of Naomi.
    sigset_t pipe;
    sigemptyset(&pipe);
    sigaddset(&pipe, SIGPIPE);
    ::pthread_sigmask(SIG_BLOCK, &pipe, nullptr);

    const std::string name = m_command.args.empty() ? "Nothing" : std::filesystem::path(m_command.args.front()).filename().string();
    Fd in_read, in_write, out_read, out_write, err_read, err_write, self;
    pid_t pid = 0;
    int trouble = m_bell < 0 ? EMFILE : 0;
    if (!trouble && !(make_pipe(in_read, in_write) && make_pipe(out_read, out_write) && make_pipe(err_read, err_write))) trouble = errno;
    if (!trouble) trouble = spawn(m_command, in_read.n, out_write.n, err_write.n, pid);
    if (trouble) {
        m_side.ended(End::NotStarted, name + " could not be started: " + std::strerror(trouble) + ".");
        return;
    }
    in_read.shut();
    out_write.shut();
    err_write.shut();
    self.n = static_cast<int>(::syscall(SYS_pidfd_open, pid, 0));   // -1 on an old kernel: its silence says it then
    for (const int fd : {in_write.n, out_read.n, err_read.n}) ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);

    std::string unsent, last_words;
    std::size_t sent = 0;
    bool sense = true;
    std::array<char, 65536> buf;
    const auto hear = [&](Fd& fd, bool err) {   // what there is, once; false at its end
        const auto n = ::read(fd.n, buf.data(), buf.size());
        if (n > 0 && err) {
            last_words.append(buf.data(), static_cast<std::size_t>(n));
            if (last_words.size() > kLastWords) last_words.erase(0, last_words.size() - kLastWords);
        } else if (n > 0) sense = sense && m_side.heard({buf.data(), static_cast<std::size_t>(n)});
        else if (n == 0 || (errno != EINTR && errno != EAGAIN)) { fd.shut(); return false; }
        return n > 0;
    };
    const auto over = [&](End how, std::string why, bool gone) {
        end_it(pid, gone);
        for (int i = 0; i < 100 && err_read.n >= 0 && hear(err_read, true); ++i) {}
        while (last_words.ends_with('\n')) last_words.pop_back();
        if (!last_words.empty()) why += "\n" + last_words;
        if (!enough.stop_requested()) m_side.ended(how, why);
    };

    for (;;) {
        if (enough.stop_requested()) { in_write.shut(); end_it(pid, false); return; }
        if (sent == unsent.size() && in_write.n >= 0) { unsent = m_side.more(); sent = 0; }

        int wait = -1;
        if (const auto left = m_side.patience()) {
            if (left->count() <= 0) { over(End::Wedged, name + " stopped answering.", false); return; }
            wait = static_cast<int>(std::min<long long>(left->count() + 1, 60'000));
        }
        pollfd p[5] = {{m_bell, POLLIN, 0}, {out_read.n, POLLIN, 0}, {err_read.n, POLLIN, 0}, {self.n, POLLIN, 0},
                       {sent < unsent.size() ? in_write.n : -1, POLLOUT, 0}};   // -1 is skipped
        if (::poll(p, 5, wait) <= 0) continue;
        if (p[0].revents) { std::uint64_t n = 0; [[maybe_unused]] const auto r = ::read(m_bell, &n, sizeof n); }
        if (p[2].revents) hear(err_read, true);
        if (p[1].revents) hear(out_read, false);
        if (!sense) { over(End::Rubbish, name + " said something that makes no sense.", false); return; }
        if (p[4].revents) {
            const auto n = ::write(in_write.n, unsent.data() + sent, unsent.size() - sent);
            if (n > 0) sent += static_cast<std::size_t>(n);
            else if (n < 0 && errno != EINTR && errno != EAGAIN) in_write.shut();   // it goes, or will be found silent
        }
        if (p[3].revents || out_read.n < 0) {
            for (int i = 0; i < 1000 && out_read.n >= 0 && sense && hear(out_read, false); ++i) {}
            // Its pipes shut a moment before it counts as ended, and how it ended is worth that moment.
            pollfd ended{self.n, POLLIN, 0};
            if (!p[3].revents && self.n >= 0) ::poll(&ended, 1, static_cast<int>(kGrace.count()));
            int status = 0;
            const bool gone = ::waitpid(pid, &status, WNOHANG) == pid;
            over(End::Gone, name + (gone && WIFSIGNALED(status) ? std::string(" crashed (") + ::strsignal(WTERMSIG(status)) + ")." : " stopped by itself."), gone);
            return;
        }
    }
}

}  // namespace naomi::core
