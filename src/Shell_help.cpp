#include "Shell.hpp"
#include "core/Formatters.hpp"   // install_line
#include "core/Proc.hpp"

#include <gdkmm/clipboard.h>
#include <glibmm/fileutils.h>

#include <algorithm>
#include <filesystem>

// Shell_help.cpp -- LANGUAGE HELP. What a language server finds wrong with the
// text, as it is typed. Which servers there are is core/Servers, running them is
// LanguageHelp; the marks in the text are EditorPane's.

namespace naomi {

namespace {
// How many files the servers are told about, those looked at last: each costs one
// 300 MB if it includes GTK, and a tab nobody looks at needs no errors.
constexpr std::size_t kFollowed = 3;

std::string counted(int n, const std::string& what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }
std::string install(const std::string& program, const std::string& fedora, const std::string& debian, const std::string& arch) {
    std::string os;
    try { os = Glib::file_get_contents("/etc/os-release"); } catch (const Glib::Error&) {}
    return core::install_line({program, {}, {}, program, fedora, debian, arch}, os);
}
std::string install(const core::Server& s) { return install(s.program, s.fedora, s.debian, s.arch); }
std::string install(const core::Server::Needs& n) { return install(n.program, n.fedora, n.debian, n.arch); }
}  // namespace

bool Shell::checks_typing() const {  // help: the switch
    return m_settings.get(core::choices::kCheckTyping) != "no";
}

bool Shell::offers_typing() const {  // help: and the other
    return m_settings.get(core::choices::kOfferTyping) != "no";
}

// Which files the servers know of. Asked again whenever a tab, a name, a language or
// the switch may have changed; nothing happens if none has.
void Shell::follow_help() {  // help
    std::erase_if(m_looked_at, [this](const std::weak_ptr<Tab>& w) {
        const auto t = w.lock();
        return !t || t == m_tab || std::find(m_tabs.begin(), m_tabs.end(), t) == m_tabs.end();
    });
    if (m_tab) m_looked_at.insert(m_looked_at.begin(), m_tab);
    std::vector<LanguageHelp::File> files;
    const bool on = checks_typing();
    for (const auto& t : m_tabs) {
        if (t->asleep) continue;
        const auto language = t->pane.language_id();
        const bool can = on && !t->doc.path.empty() && core::server_for(language);
        t->pane.check(can);
        const auto* server = can ? core::server_for(language) : nullptr;
        t->pane.offer(server ? server->leads : std::vector<std::string>{}, server ? server->letters : "", can, offers_typing());
        if (!can) t->pane.set_faults({});
        const auto seen = std::find_if(m_looked_at.begin(), m_looked_at.end(), [&](const auto& w) { return w.lock() == t; });
        if (can && seen - m_looked_at.begin() < static_cast<std::ptrdiff_t>(kFollowed)) files.push_back({t->doc.path, language, t->pane.plain()});
    }
    const auto code = core::find_layout(m_tree.root()).code;
    m_help.follow(files, code.empty() ? m_tree.root() : code);
    paint_help();
}

void Shell::on_help_news(const std::string& path, bool faults) {  // help: it is about the text as it is now
    const auto tab = tab_of(path);
    const auto* r = m_help.of(path);
    if (!tab || !r) return;
    if (r->state != LanguageHelp::State::Checked) tab->pane.set_faults({});
    else if (faults) tab->pane.set_faults(r->faults);
    if (tab == m_tab) paint_help();
}

void Shell::paint_help() {  // help: in the status line
    using State = LanguageHelp::State;
    const auto* r = m_tab ? m_help.of(m_tab->doc.path) : nullptr;
    m_status_help.set_visible(r != nullptr);
    if (!r) return;
    const std::string& server = r->server->program;
    std::string text = "Not checked", more;
    switch (r->state) {
        case State::Checking: text = "Checking…"; more = server + " is reading this file and what it includes"; break;
        case State::Checked: {
            const auto [errors, warnings] = m_tab->pane.faults();
            text = errors + warnings == 0 ? "No errors" : (errors ? counted(errors, "error") : "") + (errors && warnings ? ", " : "") + (warnings ? counted(warnings, "warning") : "");
            more = errors + warnings == 0 ? "As far as " + server + " can tell" : "Click for the next one (Ctrl+F8)";
            if (r->server->flags) more += r->flags.empty() ? ". It is guessing how this file is built: there is no compile_commands.json" : ". It knows how this is built from " + with_tilde(r->flags);
            break;
        }
        case State::Unknown: more = server + " doesn't know how this file is built. Click to read more"; break;
        case State::Missing: more = server + " is not installed. Click to read more"; break;
        case State::Unable: more = server + " finds errors with " + r->server->needs.program + ", which is not installed. Click to read more"; break;
        case State::Stopped: more = server + " kept stopping. Click to try again\n" + r->why; break;
        case State::TooMuch: more = "This file is too big, or its lines are too long"; break;
    }
    m_status_help.set_label(text);
    m_status_help.set_tooltip_text(more);
}

void Shell::on_help_asked() {  // help: a click on it in the status line
    using State = LanguageHelp::State;
    const auto* r = m_tab ? m_help.of(m_tab->doc.path) : nullptr;
    if (!r) return;
    const core::Server& s = *r->server;
    if (r->state == State::Checked) on_step_fault(1);
    if (r->state == State::Checking) say(s.program + " is reading this file and what it includes");
    if (r->state == State::TooMuch) say("This file is too big, or its lines are too long, to be checked while typing");
    if (r->state == State::Stopped) {
        say("Starting " + s.program + " again");
        m_help.try_again();
    }
    if (r->state == State::Missing)
        offer_line(s.program + " is not installed", "Naomi marks errors in " + s.title + " with it while you type, and never installs anything itself.", install(s));
    if (r->state == State::Unable)
        offer_line(s.needs.program + " is not installed", s.program + " finds the errors in " + s.title + " with it, and without it says that there are none. "
                   "Naomi never installs anything itself.", install(s.needs));
    if (r->state == State::Unknown)
        offer_line(s.program + " doesn't know how “" + core::doc_display_name(m_tab->doc) + "” is built",
                   "It can't find a header that this file includes, so most of what it would mark isn't wrong. The compiler's flags are in a file called "
                   "compile_commands.json, next to the code or in its build folder. CMake writes it, if CMakeLists.txt asks for it below project() "
                   "and the project is built again.", "set(CMAKE_EXPORT_COMPILE_COMMANDS ON)", "This asks for it:");
}

void Shell::on_step_fault(int by) {  // help: Ctrl+F8
    if (!m_tab) return;
    end_comparison(m_tab);
    const auto f = m_tab->pane.step_fault(by);
    m_tab->pane.focus_text();
    if (f) { say(f->message.substr(0, f->message.find('\n'))); return; }
    const auto* r = m_help.of(m_tab->doc.path);
    say(!checks_typing()                             ? "Errors aren't marked while typing: that is switched off"
        : !r                                         ? "Naomi marks no errors in " + m_tab->pane.language() + (m_tab->doc.path.empty() ? " that isn't saved yet" : "")
        : r->state == LanguageHelp::State::Checked   ? "No errors in this file"
        : r->state == LanguageHelp::State::Checking  ? r->server->program + " is still reading this file"
                                                     : "This file isn't checked: a click on that in the status line says why");
}

void Shell::help_missing(const core::Server& s) {  // help: once
    const auto line = install(s);
    say(s.program + " is not installed, so errors aren't marked" + (line.empty() ? "" : ". This installs it: " + line));
}

void Shell::help_unable(const core::Server& s) {  // help: once, too
    const auto line = install(s.needs);
    say(s.needs.program + " is not installed, so errors in " + s.title + " aren't marked" + (line.empty() ? "" : ". This installs it: " + line));
}

}  // namespace naomi
