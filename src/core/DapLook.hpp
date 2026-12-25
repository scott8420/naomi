#pragma once
#include "core/Dap.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

// What Dap.cpp and DapLook.cpp share: gdb's Python is given DapLook.py, asked by it,
// and what it prints is read.
namespace naomi::core {

using SeenVars = std::map<std::string, std::string>;     // path -> value

// Commands for gdb's prompt. The first makes the second possible.
std::string look_setup();
std::string look_request(const Dap::Look& what);
std::optional<std::vector<Dap::Var>> read_look(const std::string& printed);
// Marks what has changed since `before`, and keeps the values in `now`.
void compare_vars(std::vector<Dap::Var>& rows, const SeenVars& before, SeenVars& now);

}  // namespace naomi::core
