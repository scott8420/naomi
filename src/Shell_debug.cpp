#include "Shell.hpp"
#include "Log.hpp"
#include "core/BuildLog.hpp"
#include "core/Formatters.hpp"   // install_line
#include "core/Terminal.hpp"     // terminal_env

#include <glibmm/fileutils.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>

#include <filesystem>
#include <utility>

// Shell_debug.cpp -- DEBUGGING. F5, the steps, the breakpoints, and going to where
// the program stands. gdb is spoken to by core/Dap; what is debugged and where it
// stops is kept by core/DebugPlan.
//
// Two texts of a file matter: the one here, and the one the program was built from.
// gdb knows only the second. built_text and line_now are the way between them.

namespace fs = std::filesystem;

namespace naomi {

namespace {
constexpr unsigned kCalm = 150;   // ms: a step takes less, and nothing should flicker for it

std::string file_of(const std::string& path) { return fs::path(path).filename().string(); }

std::string ask_disk(const std::string& path) {
    core::TextFile file;
    std::string why;
    return core::read_text_file(path, file, why) ? file.text : "";
}

int moved_line(const std::string& from, const std::string& to, int line) {
    return from == to ? line : core::place_now(from, to, {"", line, 0}).first;
}
}  // namespace

std::string Shell::debug_file() const {  // debug
    return (fs::path(Glib::get_user_data_dir()) / "naomi" / "debug.json").string();
}

void Shell::save_plan() {  // debug
    if (!std::exchange(m_plan_due, false)) return;
    // The lines are the file's. What isn't saved may be gone the next time.
    core::DebugPlan plan = m_plan;
    for (const auto& t : m_tabs) if (t->doc.dirty && !t->asleep) settle_on_disk(plan, *t);
    std::string why;
    if (!plan.save(debug_file(), why))
        if (auto lg = log::get(log::Area::Io)) lg->warn("breakpoints not saved: {}", why);
}

void Shell::settle_on_disk(core::DebugPlan& plan, const Tab& tab) {  // debug: where they are without what isn't saved
    const auto all = plan.of(tab.doc.path);
    if (all.empty()) return;
    const std::string here = tab.pane.text(), there = ask_disk(tab.doc.path);
    for (const auto& s : all) plan.settle(s.id, moved_line(here, there, s.line));
}

std::string Shell::debug_folder() const {  // debug: where it runs, and what the line is remembered for
    const auto code = core::find_layout(m_tree.root()).code;
    if (!code.empty()) return code;
    if (!m_tree.root().empty()) return m_tree.root();
    return m_tab && !m_tab->doc.path.empty() ? fs::path(m_tab->doc.path).parent_path().string() : "";
}

// ── The breakpoints ────────────────────────────────────────────────────────

void Shell::on_breakpoint(int line) {  // debug: Ctrl+F9, and a click beside the numbers
    if (!m_tab) return;
    const auto& tab = *m_tab;
    if (tab.doc.path.empty()) { say("Save it first: a breakpoint needs a file"); return; }
    if (!core::can_stop_in(tab.pane.language_id())) { say("gdb can't stop in " + tab.pane.language()); return; }
    core::choices::breakpoint(m_choices, m_desk, tab.doc.path, line);
}

// Every breakpoint made, taken away, undone and redone ends here; and a new line to run.
void Shell::on_plan_changed(const std::string& id, const std::string& path) {  // debug
    m_plan_due = true;
    session_changed();   // and it is saved with that
    if (!id.starts_with("stop:")) { follow_debug(); return; }
    if (const auto tab = tab_of(path); tab && !tab->asleep) paint_stops(*tab);
    if (m_dap) m_dap->stop_at(stops_for_gdb());
}

void Shell::paint_stops(Tab& tab) {  // debug: and where the program stands
    tab.pane.stoppable(core::can_stop_in(tab.pane.language_id()));
    std::vector<EditorPane::StopMark> all;
    for (const auto& s : m_plan.of(tab.doc.path)) {
        const auto sent = m_debug.sent.find(s.id);
        const auto bound = sent == m_debug.sent.end() ? m_debug.bound.end() : m_debug.bound.find(sent->second);
        all.push_back({s.id, s.line, !m_dap || bound == m_debug.bound.end() || bound->second.known});
    }
    tab.pane.set_stops(all);
    const bool here = m_debug.line > 0 && m_debug.path == tab.doc.path;
    tab.pane.stand_at(here ? line_now(tab.doc.path, m_debug.line) : 0, m_debug.first);
}

void Shell::settle_stops(const Tab& tab) {  // debug: its text has changed, and moved them
    for (const auto& [id, line] : tab.pane.stops())
        if (m_plan.settle(id, line)) m_plan_due = true;
    if (m_plan_due) session_changed();
}

// ── The two texts ──────────────────────────────────────────────────────────

const std::string& Shell::built_text(const std::string& path) {  // debug
    const auto had = m_debug.texts.find(path);
    if (had != m_debug.texts.end()) return had->second;
    // Not written since the program was: the disk has it. Otherwise what Naomi built,
    // or first saw, is closer.
    std::error_code ec;
    const auto written = fs::last_write_time(path, ec);
    const auto was = m_built.find(path);
    return m_debug.texts[path] = !ec && written > m_debug.built && was != m_built.end() ? was->second : ask_disk(path);
}

int Shell::line_now(const std::string& path, int line) {  // debug: from the program's to ours
    const auto tab = tab_of(path);
    return moved_line(built_text(path), tab && !tab->asleep ? tab->pane.text() : ask_disk(path), line);
}

core::Dap::Stops Shell::stops_for_gdb() {  // debug: in the lines of the text the program was built from
    core::Dap::Stops all;
    decltype(m_debug.sent) sent;
    for (const auto& [id, s] : m_plan.stops()) {
        const auto had = m_debug.sent.find(id);   // gdb has it: its text may have moved since, its code has not
        const auto tab = tab_of(s.path);
        sent[id] = had != m_debug.sent.end() ? had->second
                 : std::pair(s.path, moved_line(tab && !tab->asleep ? tab->pane.text() : ask_disk(s.path), built_text(s.path), s.line));
        all[sent[id].first].push_back(sent[id].second);
    }
    m_debug.sent = std::move(sent);
    return all;
}

// ── Starting ───────────────────────────────────────────────────────────────

void Shell::follow_debug() {  // debug: the panel, for the folder that is open
    if (m_dap) return;
    const std::string folder = debug_folder();
    if (folder == m_debug.folder && !folder.empty() && m_plan.run_line(folder).empty()) return;   // leave what is half typed
    m_debug.folder = folder;
    m_debug_pane.set_line(m_plan.run_line(folder));
}

void Shell::on_show_debug() {  // debug: the panel
    if (m_debug_pane.get_visible()) { close_debug(); return; }
    open_debug();
    if (!m_dap) m_debug_pane.focus_line();
}

void Shell::open_debug() {  // debug
    follow_debug();
    if (!m_dap && m_debug_pane.line().empty() && !m_debug.folder.empty())
        if (const auto built = core::built_programs(m_debug.folder); !built.empty()) m_debug_pane.set_line(built.front());
    show_below(&m_debug_pane);
}

void Shell::close_debug() {  // debug: the program goes on
    show_below(nullptr);
    focus_text();
}

void Shell::on_debug() {  // debug: F5
    if (m_dap) {
        on_step(core::Dap::Step::Go);
        return;
    }
    if (m_dialogs > 0) return;
    const bool seen = m_debug_pane.get_visible();
    open_debug();
    if (m_debug.folder.empty()) { say("Open the project's folder to debug it (Ctrl+Shift+O)"); return; }
    if (m_debug_pane.line().empty() || (!seen && m_plan.run_line(m_debug.folder).empty())) {   // the first time: is it this one?
        m_debug_pane.focus_line();
        m_debug_pane.note(m_debug_pane.line().empty() ? "Nothing is built here yet (Ctrl+Shift+B). Or type what to debug: Enter starts it"
                                                      : "Is this what to debug? Enter starts it");
        return;
    }
    start_debug(m_debug_pane.line());
}

void Shell::start_debug(const std::string& line) {  // debug
    const auto no = [this](const std::string& why) {
        m_debug_pane.note(why, true);
        m_debug_pane.focus_line();
    };
    const auto wanted = core::parse_run_line(line, Glib::get_home_dir());
    if (!wanted.why.empty()) { no(wanted.why); return; }
    if (wanted.args.empty()) { no("Which program? Type it as in a terminal: ./build/program"); return; }

    auto args = wanted.args;
    fs::path program(args[0]);
    std::error_code ec;
    if (program.is_relative()) {
        const auto here = fs::path(m_debug.folder) / program;
        const bool plain = args[0].find('/') == std::string::npos;
        const auto elsewhere = plain && !fs::exists(here, ec) ? core::find_program(args[0]) : "";
        program = elsewhere.empty() ? here : fs::path(elsewhere);
    }
    args[0] = program.lexically_normal().string();
    const std::string name = file_of(args[0]);
    const auto look = core::look_at_program(args[0]);
    using Kind = core::Built::Kind;
    if (look.kind == Kind::None) { no("There is no " + wanted.args[0] + " in " + with_tilde(m_debug.folder) + ". Is it built (Ctrl+Shift+B)?"); return; }
    if (look.kind == Kind::NotAllowed) { no(name + " may not be run: chmod +x makes it a program"); return; }
    if (look.kind == Kind::Script) { no(name + " is not a compiled program, and gdb debugs only those"); return; }
    if (look.library) { no(name + " is a library: debug a program that uses it"); return; }
    const std::string gdb = core::find_program("gdb");
    if (gdb.empty()) {
        std::string os;
        try { os = Glib::file_get_contents("/etc/os-release"); } catch (const Glib::Error&) {}
        offer_line("gdb is not installed", "Naomi debugs with it, and never installs anything itself.",
                   core::install_line({"gdb", "", {}, "gdb", "sudo dnf install gdb", "sudo apt install gdb", "sudo pacman -S gdb"}, os));
        return;
    }
    if (line != m_plan.run_line(m_debug.folder)) core::choices::run_line(m_choices, m_desk, m_debug.folder, line);

    std::string why;
    const std::string tty = m_debug_pane.program.begin(why);
    if (tty.empty()) { no("There is no terminal for it: " + why); return; }

    forget_debugged();
    m_debug.name = name;
    m_debug.built = fs::last_write_time(args[0], ec);
    if (!look.lines) m_debug.note = name + " doesn't say which line is where: build it with -g to stop at lines";
    else for (const auto& t : m_tabs) {
        if (t->asleep || !core::is_inside(t->doc.path, m_debug.folder) || !core::can_stop_in(t->pane.language_id())) continue;
        const auto written = fs::last_write_time(t->doc.path, ec);
        if (!t->doc.dirty && (ec || written <= m_debug.built)) continue;
        m_debug.note = file_of(t->doc.path) + " has changed since " + name + " was built (Ctrl+Shift+B)";
        break;
    }

    char** ours = g_get_environ();
    auto env = core::terminal_env(ours);
    g_strfreev(ours);
    const auto set = [&env](const std::string& key, const std::string& value) {
        std::erase_if(env, [&](const std::string& v) { return v.starts_with(key + "="); });
        env.push_back(key + "=" + value);
    };
    set("TERM", "xterm-256color");
    set("COLORTERM", "truecolor");
    set("NAOMI_OWN_WINDOW", "1");   // Naomi in Naomi: without it the second one hands over to us, and ends (App.cpp)
    for (const auto& [key, value] : wanted.env) set(key, value);

    if (auto lg = log::get(log::Area::Io)) lg->info("debug '{}' in '{}'", args[0], m_debug.folder);
    m_debug.seen = core::Dap::State::Starting;
    m_dap = std::make_unique<core::Dap>(core::gdb_command(gdb, tty), core::Dap::Program{args, env, m_debug.folder}, stops_for_gdb(),
                                        [this] { m_debug_news.emit(); });
    paint_debug();
}

// ── While it runs ──────────────────────────────────────────────────────────

void Shell::on_step(core::Dap::Step how) {  // debug: F5, F10, F11, Shift+F11
    if (!m_dap) return;
    if (m_dap->step(how)) on_debug_news();
    else if (m_debug.seen == core::Dap::State::Running) say("It is running: F6 pauses it");   // not between two steps
}

void Shell::on_debug_pause() {  // debug: F6
    if (m_dap && !m_dap->pause() && m_debug.seen == core::Dap::State::Stopped) say("It stands still already: F5 lets it go on");
}

void Shell::on_debug_stop() {  // debug: Shift+F5
    if (!m_dap) return;
    m_debug.stopping = true;
    m_dap->end();
}

void Shell::on_debug_news() {  // debug: from gdb's thread
    if (!m_dap) return;
    const auto now = m_dap->now();
    if (now.bound != m_debug.bound) on_bound(now.bound);
    using State = core::Dap::State;
    if (now.state == State::Ended) { on_debug_ended(now); return; }
    if (now.state == State::Stopped) {
        m_debug_calm.disconnect();
        m_debug.seen = State::Stopped;
        if (now.stops != m_debug.stops) {
            m_debug.stops = now.stops;
            on_stopped(now);
        }
        paint_debug();
    } else if (now.state == State::Running && m_debug.seen != State::Running && !m_debug_calm.connected()) {
        m_debug_calm = Glib::signal_timeout().connect([this] {
            if (!m_dap || m_dap->now().state != State::Running) return false;
            m_debug.seen = State::Running;
            stand_nowhere();
            paint_debug();
            return false;
        }, kCalm);
    }
}

// gdb has looked for the lines: a line without code is really the next one with some.
void Shell::on_bound(const std::map<std::pair<std::string, int>, core::Dap::Bound>& bound) {  // debug
    m_debug.bound = bound;
    for (const auto& [id, sent] : m_debug.sent) {
        const auto b = bound.find(sent);
        if (b == bound.end() || !b->second.known || !m_debug.settled.insert(id).second || b->second.line == sent.second) continue;
        if (m_plan.settle(id, line_now(sent.first, b->second.line))) m_plan_due = true;
    }
    for (const auto& t : m_tabs) if (!t->asleep) paint_stops(*t);
}

void Shell::stand_nowhere() {  // debug
    m_debug.line = 0;
    for (const auto& t : m_tabs) if (!t->asleep) t->pane.stand_at(0);
}

void Shell::on_stopped(const core::Dap::Now& now) {  // debug
    stand_nowhere();
    // Where our own text is: the innermost call may be deep in a library.
    std::size_t at = 0;
    while (at < now.frames.size() && now.frames[at].path.empty()) ++at;
    const bool ours = at < now.frames.size();
    const std::string in = now.frames.empty() ? "" : now.frames[0].name.empty() ? "code without a name" : now.frames[0].name + "()";
    const std::string signal = core::signal_words(now.signal);

    std::string what = now.reason == "signal" ? signal + (in.empty() ? "" : " in " + in)
                     : now.reason == "refused" ? "gdb can't do that step here: it is in " + in
                     : now.reason == "pause" ? "Paused" + (in.empty() ? "" : " in " + in)
                     : now.reason.find("breakpoint") != std::string::npos ? "At a breakpoint in " + in
                     : "In " + in;
    if (ours) {
        const auto& f = now.frames[at];
        m_debug.path = core::tidy_path(f.path);
        m_debug.line = f.line;
        m_debug.first = at == 0;
        if (m_dialogs == 0) {
            if (!m_tab || m_tab->doc.path != m_debug.path) leave();   // Alt+Left goes back
            open_target({m_debug.path, 0, 0});
        }
        const int line = line_now(m_debug.path, f.line);
        what += (at == 0 ? "" : ", called from " + (f.name.empty() ? "" : f.name + "()")) + "   ·   " + file_of(f.path) + ":" + std::to_string(line);
        if (const auto tab = tab_of(m_debug.path); tab && !tab->asleep) {
            tab->pane.show_line(line);
            paint_stops(*tab);
        }
    } else what += ". There is no source for it here";
    m_debug.where = what;
    if (now.reason == "signal" || now.reason == "refused") say(what);
    if (!is_active()) present();   // the program's own window may be over ours
}

void Shell::forget_debugged() {  // debug: all but the folder
    Debugging fresh;
    fresh.folder = m_debug.folder;
    m_debug = std::move(fresh);
}

void Shell::on_debug_ended(const core::Dap::Now& now) {  // debug
    m_debug_calm.disconnect();
    const std::string said = !now.trouble.empty() ? now.trouble
                           : m_debug.stopping ? m_debug.name + " was stopped"
                           : now.signal ? m_debug.name + " was ended by " + core::signal_words(now.signal)
                           : now.code ? m_debug.name + " has ended, exit code " + std::to_string(*now.code)
                           : m_debug.name + " was stopped";
    if (auto lg = log::get(log::Area::Io)) lg->info("debug: {}", said);
    m_dap.reset();
    m_debug_pane.program.end();
    forget_debugged();
    for (const auto& t : m_tabs) if (!t->asleep) paint_stops(*t);
    paint_debug();
    m_debug_pane.note(said, !now.trouble.empty());
    say(said);
    follow_debug();   // another folder may be open by now
}

void Shell::paint_debug() {  // debug: the panel, and which keys do something
    using State = core::Dap::State;
    using Look = DebugPane::Look;
    m_debug_pane.paint(!m_dap ? Look::None : m_debug.seen == State::Starting ? Look::Starting
                       : m_debug.seen == State::Running ? Look::Running : Look::Stopped);
    for (const char* name : {"debug-pause", "debug-stop", "debug-over", "debug-into", "debug-out"})
        if (auto a = std::dynamic_pointer_cast<Gio::SimpleAction>(lookup_action(name))) a->set_enabled(static_cast<bool>(m_dap));
    if (!m_dap) return;
    const std::string what = m_debug.seen == State::Starting ? "Starting " + m_debug.name : m_debug.seen == State::Running ? m_debug.name + " is running" : m_debug.where;
    m_debug_pane.note(what + (m_debug.note.empty() ? "" : "   ·   " + m_debug.note));
}

// Quitting would end it. True: they are being asked, don't close yet.
bool Shell::ask_about_debug() {  // debug
    if (!m_dap || m_end_debug) return false;
    if (m_dialogs > 0) return true;
    ask("Quit while " + m_debug.name + " is being debugged?", "It would be stopped.", {"Cancel", "Quit"}, [this](int answer) {
        m_quitting = false;   // backing out: ask about unsaved files again next time
        if (answer != 1) return;
        m_quitting = m_end_debug = true;
        Glib::signal_idle().connect_once([this] { close(); });
    });
    return true;
}

}  // namespace naomi
