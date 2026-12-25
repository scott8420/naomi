#include "Shell.hpp"

#include <filesystem>
#include <utility>

// Shell_look.cpp -- LOOKING. What is known of the program where it stands: the call
// stack, the variables, the watch list. core/Dap reads them, the panes in DebugPane
// show them; which call, what is opened and what is watched is decided here.

namespace fs = std::filesystem;

namespace naomi {

namespace {
constexpr int kAtOnce = 100;   // of what is in a value

std::string file_of(const std::string& path) { return fs::path(path).filename().string(); }
}  // namespace

std::string Shell::stand_in(const core::Dap::Now& now, int at) {  // look: shows a call of the stack; says where it is
    stand_nowhere();
    if (at < 0 || at >= static_cast<int>(now.frames.size()) || now.frames[static_cast<std::size_t>(at)].path.empty()) return ". There is no source for it here";
    const auto& f = now.frames[static_cast<std::size_t>(at)];
    m_debug.path = core::tidy_path(f.path);
    m_debug.line = f.line;
    m_debug.first = at == 0;
    if (m_dialogs == 0) {
        if (!m_tab || m_tab->doc.path != m_debug.path) leave();   // Alt+Left goes back
        open_target({m_debug.path, 0, 0});
    }
    const int line = line_now(m_debug.path, f.line);
    if (const auto tab = tab_of(m_debug.path); tab && !tab->asleep) {
        tab->pane.show_line(line);
        paint_stops(*tab);
    }
    return (at == 0 ? "" : ", called from " + (f.name.empty() ? "code without a name" : f.name)) + "   ·   " + file_of(f.path) + ":" + std::to_string(line);
}

void Shell::on_call(int at) {  // look: chosen in the stack
    if (!m_dap) return;
    const auto now = m_dap->now();
    if (now.state != core::Dap::State::Stopped || now.stops != m_debug.stops || at < 0 || at >= static_cast<int>(now.frames.size())) return;
    ask_look(at);
    const auto& f = now.frames[static_cast<std::size_t>(at)];
    m_debug.where = "In " + (f.name.empty() ? "code without a name" : f.name) + stand_in(now, at);
    if (at > 0 && !f.path.empty())   // it isn't the one it was called from: it is the one that waits
        m_debug.where = f.name + " waits here   ·   " + file_of(f.path) + ":" + std::to_string(line_now(m_debug.path, f.line));
    paint_debug();
    paint_look();
}

void Shell::ask_look(int frame) {  // look: tells gdb what is to be shown
    if (m_dap) m_dap->look({m_plan.watches(m_debug.folder), m_open_vars, m_debug.stops, frame});
}

void Shell::paint_look() {  // look: the variables and the stack
    using State = core::Dap::State;
    const auto now = m_dap ? m_dap->now() : core::Dap::Now{};
    if (m_dap && m_debug.seen == State::Stopped && now.state == State::Stopped) {
        std::vector<CallsPane::Call> calls;
        for (const auto& f : now.frames) {
            const std::string path = f.path.empty() ? "" : core::tidy_path(f.path);
            const auto tab = path.empty() ? nullptr : tab_of(path);
            const int line = tab && !tab->asleep ? line_now(path, f.line) : f.line;
            calls.push_back({f.name, path.empty() ? "" : file_of(path) + ":" + std::to_string(line), path});
        }
        m_debug_pane.calls.show(calls, now.at);
        if (now.vars) m_debug_pane.vars.show(*now.vars);   // else what was there stays until they come: a step doesn't flicker
        return;
    }
    if (m_dap && m_debug.seen == State::Stopped) return;   // between two steps
    std::vector<core::Dap::Var> rows;
    for (const auto& w : m_plan.watches(m_debug.folder)) rows.push_back({w, "", "", "\x1fwatch\x1f" + w, core::Dap::Var::Kind::Watch});
    m_debug_pane.vars.show(rows);
    m_debug_pane.calls.show({}, 0);
}

void Shell::on_open_var(const std::string& path, bool open) {  // look
    if (open) m_open_vars[path] = kAtOnce;
    else m_open_vars.erase(path);
    ask_look();
}

void Shell::on_more_vars(const std::string& path) {  // look
    m_open_vars[path] += kAtOnce;
    ask_look();
}

void Shell::on_watch(const std::string& what) {  // look
    if (m_debug.folder.empty()) { say("Open the project's folder first: what is watched is kept for it"); return; }
    if (!core::choices::watch(m_choices, m_desk, m_debug.folder, what)) say(what + " is watched already");
}

void Shell::on_watch_here() {  // look: what is selected in the text, or the name at the caret
    if (!in_the_text()) return;
    std::string what = m_tab->pane.selected_line();
    if (what.empty()) what = m_tab->pane.name_here();
    if (what.empty()) { say("There is no name here to watch"); return; }
    if (!m_debug_pane.get_visible()) open_debug();
    on_watch(what);
}

}  // namespace naomi
