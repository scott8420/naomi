#include "Shell.hpp"
#include "Log.hpp"
#include "core/Formatters.hpp"   // install_line
#include "core/Proc.hpp"
#include "core/TextFile.hpp"

#include <glibmm/fileutils.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>

#include <algorithm>
#include <filesystem>
#include <utility>

// Shell_git.cpp -- GIT. The marks in the tree and beside the lines, and the branch.
// What git says is core/Git, kept fresh by GitWatch; which lines changed is
// core/Diff. Nothing here changes a repository.

namespace fs = std::filesystem;

namespace naomi {

void Shell::follow_git() {  // git: which repositories are in view
    std::set<std::string> places;
    std::error_code ec;
    if (!m_tree.root().empty()) {
        places.insert(m_tree.root());
        places.insert(m_tree.layout().code);   // its branch shows even while it is shut
        for (const auto& f : m_tree.open_folders()) if (fs::exists(fs::path(f) / ".git", ec)) places.insert(f);
    }
    if (m_tab && !m_tab->doc.path.empty()) places.insert(fs::path(m_tab->doc.path).parent_path().string());
    if (!m_git_missing && core::find_program("git").empty()) {
        for (const auto& p : places) m_git_missing = m_git_missing || !core::git_top(p).empty();
        if (m_git_missing) {
            std::string os;
            try { os = Glib::file_get_contents("/etc/os-release"); } catch (const Glib::Error&) {}
            const std::string line = core::install_line({"git", "", {}, "git", "sudo dnf install git", "sudo apt install git", "sudo pacman -S git"}, os);
            say("git is not installed, so changes are not marked" + (line.empty() ? "" : ". This installs it: " + line));
        }
    }
    if (!m_git_missing) m_git.follow(places);
}

void Shell::on_git_news() {  // git
    m_tree.repaint();
    if (m_info.out()) { paint_info(); ask_commit(); }
    update_status();
    mark_lines();
}

FolderPane::GitLook Shell::git_look(const std::string& path) const {  // git: what the tree says of a row
    FolderPane::GitLook look;
    if (const auto* s = m_git.of(path)) look.mark = s->mark(path);
    // Opened on src/ of a repository, the title still says its branch.
    if (const auto* s = path == m_tree.root() ? m_git.of(path) : m_git.at(path)) {
        look.branch = s->branch_name();
        look.summary = s->summary();
    }
    return look;
}

// The lines of the tab in front that differ from the last commit, typed or saved.
void Shell::mark_lines() {  // git
    if (!m_tab || m_tab->asleep) return;
    if (m_lines_work.running()) { m_lines_again = true; return; }
    m_lines_again = false;
    const TabPtr tab = m_tab;
    const auto* state = m_git.of(tab->doc.path);
    const std::string name = state ? state->name_then(tab->doc.path) : "";
    if (name.empty()) {   // no repository, or a file it hasn't seen: every line would be marked
        tab->last_commit.reset();
        tab->last_commit_key.clear();
        tab->pane.set_changes({});
        if (tab->comparing && state) no_comparison(tab, "The last commit doesn't have it.");   // there is one now, or it was renamed
        return;
    }
    const std::string key = state->head + ":" + state->top + "/" + name;
    if (key == tab->last_commit_key && !tab->last_commit) {   // asked, and there is none
        tab->pane.set_changes({});
        if (tab->comparing) no_comparison(tab, tab->last_commit_why);
        return;
    }
    std::string now = tab->pane.text();
    m_lines_size = now.size();
    m_lines_work.start([top = state->top, name, now = std::move(now), beside = tab->comparing,
                        was = key == tab->last_commit_key ? tab->last_commit : nullptr, format = tab->last_commit_format]
                       (const std::function<bool()>& stop) {
        Lines r{was, format, {}, {}, {}};
        if (!r.was) {
            const auto bytes = core::last_version(top, name, stop);
            std::string text;
            if (!bytes) r.why = "The last commit doesn't have it, or keeps only a pointer to it.";
            else if (core::decode(*bytes, text, r.format, r.why)) r.was = std::make_shared<const std::string>(std::move(text));
        }
        if (r.was && !stop()) r.changes = core::changed_lines(*r.was, now);
        if (r.was && beside && !stop()) r.beside = std::make_shared<const core::Comparison>(core::compare(*r.was, now, stop));
        return r;
    }, [this, key, weak = std::weak_ptr(tab)](Lines r) {
        if (const auto alive = weak.lock()) {
            alive->last_commit = r.was;
            alive->last_commit_key = key;
            alive->last_commit_format = r.format;
            alive->last_commit_why = r.why;
            if (!m_lines_again) {   // or it has been typed in since
                alive->pane.set_changes(r.changes);
                if (alive->comparing && r.beside) show_comparison(alive, r.beside);
                else if (alive->comparing) m_lines_again = true;   // asked for meanwhile; or there is none, and the next one says so
            }
        }
        if (m_lines_again) mark_lines();
    });
}

void Shell::mark_lines_soon() {  // git: while typing
    if (m_lines_soon.connected()) return;
    m_lines_soon = Glib::signal_timeout().connect([this] { mark_lines(); return false; },
                                                  100 + static_cast<unsigned>(std::min<std::size_t>(m_lines_size >> 14, 2000)));   // a second for 16 MB
}

}  // namespace naomi
