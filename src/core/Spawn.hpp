#pragma once
#include "core/Proc.hpp"

#include <string>
#include <vector>

#include <sys/types.h>

// What core/Proc and core/Talk share, and nobody else: starting a program.
namespace naomi::core {

struct Fd {
    int n = -1;
    Fd() = default;
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    ~Fd() { shut(); }
    void shut();
};
bool make_pipe(Fd& read, Fd& write);

std::vector<char*> pointers(std::vector<std::string>& v);   // as exec wants them

// c's program, folder and environment, with these three as its own. 0, or errno.
// It has a session to itself: a group, so that what it starts can be stopped with
// it (kill(-pid)), and no terminal.
int spawn(const Command& c, int in, int out, int err, pid_t& pid);

}  // namespace naomi::core
