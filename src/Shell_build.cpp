#include "Shell.hpp"
#include "Log.hpp"

#include <glibmm/miscutils.h>

#include <utility>

// Shell_build.cpp -- BUILDING. The project's own scripts, and going to what they
// complain about. Which scripts is core/Project; what an error looks like is
// core/BuildLog; running one is BuildPane.

namespace naomi {

void Shell::find_project() {  // build: scripts come and go, so this is asked again each time it matters
    m_project = core::built_with(core::find_project(m_tree.root()), m_tree.root(), m_settings.get(core::choices::kBuild).value_or(""), Glib::get_home_dir());
    m_build.set_project(m_project);
    const auto code = core::find_layout(m_tree.root()).code;
    m_terminal.set_home(code.empty() ? m_tree.root() : code);
    m_build_button.set_visible(m_project.any());
    follow_debug();
}

void Shell::on_job(BuildPane::Kind kind) {  // build
    if (m_dialogs > 0) return;
    if (m_build.running()) {
        show_below(&m_build);
        say("Something is running already: stop it first");
        return;
    }
    find_project();
    if (m_tree.root().empty()) { say("Open the project's folder to build it (Ctrl+Shift+O)"); return; }
    using Kind = BuildPane::Kind;
    const auto& wanted = kind == Kind::Build ? m_project.build : kind == Kind::Selftest ? m_project.selftest : m_project.install;
    if (!wanted) {
        say(kind == Kind::Build ? (m_project_file.empty() ? "There is no build.sh in this folder" : "There is no build.sh in this folder. Settings (Ctrl+,) has a build command for the project") : kind == Kind::Install ? "There is no install.sh in this folder"
                                                                                                : "This project has no selftest that Naomi knows of");
        return;
    }
    const core::Job job = kind == Kind::Install && m_build.release() ? core::released(*wanted) : *wanted;
    show_below(&m_build);
    if (!job.missing.empty()) { say(job.missing); return; }

    std::vector<TabPtr> first;   // Kate saves before a build, too
    if (job.reads_files)
        for (const auto& t : unsaved())
            if (!t->doc.path.empty() && core::is_inside(t->doc.path, m_project.folder)) first.push_back(t);
    save_these_then(std::move(first), [this, job, folder = m_project.folder] {
        if (m_build.running()) return;   // asked for twice, while saving
        if (job.reads_files) {           // what it is built from: the lines it will speak of
            m_built.clear();
            for (const auto& t : m_tabs) if (!t->asleep && !t->doc.path.empty()) m_built[t->doc.path] = t->pane.text();
        }
        if (auto lg = log::get(log::Area::Io)) lg->info("run '{}' in '{}'", job.shown, folder);
        m_build.run(job, folder);
    });
}

// Each in turn. One that isn't saved, whatever the reason, is the end of it: it has
// been said why, and building the old file would only confuse.
void Shell::save_these_then(std::vector<TabPtr> tabs, Then then) {  // build
    if (tabs.empty()) { then(); return; }
    const auto tab = tabs.back();
    tabs.pop_back();
    const auto next = [this, tabs = std::move(tabs), then] { save_these_then(tabs, then); };
    if (tab->doc.dirty) save_to(tab, tab->doc.path, next);
    else next();
}

void Shell::on_problem(const core::Problem& p) {  // build
    const std::string path = core::tidy_path(p.place.path);
    leave();
    open_target({path, 0, 0});
    const auto tab = tab_of(path);
    if (!tab || tab != m_tab) return;   // it has been said why
    if (p.place.line > 0) {
        const std::string now = tab->pane.text();
        const auto was = m_built.find(path);
        const auto [line, column] = core::place_now(was == m_built.end() ? now : was->second, now, p.place);
        tab->pane.go_to(line, column);
    }
    if (!p.message.empty()) say(p.message);
}

void Shell::on_built(const std::string& verdict) {  // build
    if (auto lg = log::get(log::Area::Io)) lg->info("{}", verdict);
    find_project();   // the selftest may be there now
    m_help.look_again();
    say(verdict);
}

void Shell::on_show_build() {  // build: the button, and Ctrl+Shift+M
    if (m_build.get_visible()) { close_build(); return; }
    find_project();
    if (!m_project.any() && !m_build.running()) {
        say(m_tree.root().empty() ? "Open the project's folder to build it (Ctrl+Shift+O)" : m_project_file.empty() ? "This folder has no build.sh, install.sh or selftest"
                                                                                                    : "This folder has no build.sh, install.sh or selftest. Settings (Ctrl+,) has a build command for the project");
        return;
    }
    show_below(&m_build);
    m_build.focus_first();
}

void Shell::close_build() {  // build: whatever runs goes on, and says so when it ends
    show_below(nullptr);
    focus_text();
}

// One panel at a time below the text: the search, the build, the debugger, the terminal, or none.
void Shell::show_below(Gtk::Widget* which) {  // build
    if (which && !m_below.get_visible())
        if (const int height = m_split.get_height(); height > 0) m_split.set_position(height * 3 / 5);
    // The keyboard may be in the one that goes, and would then be nowhere.
    auto* focus = get_focus();
    const bool lost = focus && focus->is_ancestor(m_below) && !(which && focus->is_ancestor(*which));
    m_search.set_visible(which == &m_search);
    m_build.set_visible(which == &m_build);
    m_debug_pane.set_visible(which == &m_debug_pane);
    m_terminal.set_visible(which == &m_terminal);
    m_below.set_visible(which);
    if (lost) focus_text();
}

}  // namespace naomi
