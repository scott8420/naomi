#pragma once
#include "core/Palette.hpp"

#include <optional>
#include <string>
#include <vector>

#include <sys/types.h>

// ─────────────────────────────────────────────────────────────────────────────
// core/Terminal -- the rules of the terminal panel: which shell, where it starts,
// whose a key is, what is running in it. The terminal itself is TerminalPane's.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

// $SHELL, then what the system has for this user, then /bin/sh: the first that
// can be run.
std::string users_shell(const std::string& from_env, const std::string& from_system);

// Where it starts: the project's code, the open folder, the file's own, home. The
// first of them that is there.
std::string terminal_folder(const std::string& code, const std::string& root, const std::string& file, const std::string& home);

// Our environment without what the program that started Naomi said about itself.
std::vector<std::string> terminal_env(const char* const* env);

// Must this key get past Naomi's own shortcuts? In a terminal Ctrl+W, Ctrl+P, Alt+
// anything and the F keys belong to what runs there. Naomi keeps Ctrl+Shift+letter,
// which no terminal program can tell from Ctrl+letter, and the few in kept_keys().
// `key` is GDK's name for it. Plain typing is false: nothing takes it on the way.
struct Held { bool ctrl = false, shift = false, alt = false; };
bool terminal_first(const std::string& key, Held held);

// The debugger's own keys (core/Shortcuts), which work even in the terminal of the
// program being debugged.
bool is_debug_key(const std::string& key, Held held);

// What to type for the shell to go there. None if the name has a control character
// in it: the shell would act on that as a key.
std::optional<std::string> cd_line(const std::string& folder);

// Of the shell `pid`, whose terminal's other end is `fd`.
std::string running_in(int fd, pid_t pid);    // what has the terminal, by name; "" = the shell itself, waiting
std::string folder_of(pid_t pid);             // where it is now; "" if that can't be told

// The sixteen colours programs ask for by number, out of the palette.
std::vector<std::string> terminal_colours(const Palette& p);

}  // namespace naomi::core
