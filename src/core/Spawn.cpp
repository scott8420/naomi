#include "Spawn.hpp"

#include <cerrno>
#include <csignal>
#include <map>

#include <fcntl.h>
#include <spawn.h>
#include <unistd.h>

extern char** environ;

namespace naomi::core {

void Fd::shut() {
    if (n >= 0) ::close(n);
    n = -1;
}

bool make_pipe(Fd& read, Fd& write) {
    int p[2];
    if (::pipe2(p, O_CLOEXEC) != 0) return false;
    read.n = p[0];
    write.n = p[1];
    return true;
}

std::vector<char*> pointers(std::vector<std::string>& v) {
    std::vector<char*> out;
    for (auto& s : v) out.push_back(s.data());
    out.push_back(nullptr);
    return out;
}

int spawn(const Command& c, int in, int out, int err, pid_t& pid) {
    if (c.args.empty()) return EINVAL;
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
    posix_spawn_file_actions_adddup2(&files, in, 0);
    posix_spawn_file_actions_adddup2(&files, out, 1);
    posix_spawn_file_actions_adddup2(&files, err, 2);
    if (!c.folder.empty()) posix_spawn_file_actions_addchdir_np(&files, c.folder.c_str());
    sigset_t none, pipe;
    sigemptyset(&none);
    sigemptyset(&pipe);
    sigaddset(&pipe, SIGPIPE);
    posix_spawnattr_setsigmask(&attr, &none);
    posix_spawnattr_setsigdefault(&attr, &pipe);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    const int e = ::posix_spawnp(&pid, args.front().c_str(), &files, &attr, pointers(args).data(), pointers(env).data());
    posix_spawn_file_actions_destroy(&files);
    posix_spawnattr_destroy(&attr);
    return e;
}

}  // namespace naomi::core
