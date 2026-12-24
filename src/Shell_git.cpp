#include "Shell.hpp"
#include "Log.hpp"
#include "core/Formatters.hpp"   // install_line
#include "core/Proc.hpp"
#include "core/TextFile.hpp"

#include <glibmm/fileutils.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <utility>

#include <sys/wait.h>

// Shell_git.cpp -- GIT. The marks in the tree and beside the lines, the branch,
// and handing a file to Plunk. What git says is core/Git, kept fresh by GitWatch;
// which lines changed is core/Diff. Nothing here changes a repository.

namespace fs = std::filesystem;

namespace naomi {

namespace {
std::string quoted(const std::string& path) { return "“" + fs::path(path).filename().string() + "”"; }
}  // namespace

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
        return;
    }
    const std::string key = state->head + ":" + state->top + "/" + name;
    if (key == tab->last_commit_key && !tab->last_commit) { tab->pane.set_changes({}); return; }   // asked, and there is none
    std::string now = tab->pane.text();
    m_lines_size = now.size();
    m_lines_work.start([top = state->top, name, now = std::move(now), was = key == tab->last_commit_key ? tab->last_commit : nullptr]
                       (const std::function<bool()>& stop) {
        Lines r{was, {}};
        if (!r.was) {
            const auto bytes = core::last_version(top, name, stop);
            std::string text, why;
            core::Format format;
            if (bytes && core::decode(*bytes, text, format, why)) r.was = std::make_shared<const std::string>(std::move(text));
        }
        if (r.was && !stop()) r.changes = core::changed_lines(*r.was, now);
        return r;
    }, [this, key, weak = std::weak_ptr(tab)](Lines r) {
        if (const auto alive = weak.lock()) {
            alive->last_commit = r.was;
            alive->last_commit_key = key;
            if (!m_lines_again) alive->pane.set_changes(r.changes);   // or it has been typed in since
        }
        if (m_lines_again) mark_lines();
    });
}

void Shell::mark_lines_soon() {  // git: while typing
    if (m_lines_soon.connected()) return;
    m_lines_soon = Glib::signal_timeout().connect([this] { mark_lines(); return false; },
                                                  100 + static_cast<unsigned>(std::min<std::size_t>(m_lines_size >> 14, 2000)));   // a second for 16 MB
}

// ── Comparing ──────────────────────────────────────────────────────────────

void Shell::on_compare(const std::string& path) {  // git: with the last commit, in Plunk
    if (path.empty()) { say(m_tab ? "Save it first: there is no file to compare yet" : "Open a file to compare it"); return; }
    if (m_compare_work.running()) return;
    const auto* state = m_git.of(path);
    if (!state) { say(quoted(path) + " is not in a git repository"); return; }
    const std::string name = state->name_then(path);
    if (name.empty()) { say(quoted(path) + " is new: the last commit doesn't have it"); return; }
    const auto tab = tab_of(path);
    const bool typed = tab && tab->doc.dirty;
    if (state->mark(path) == core::GitMark::None) {
        say(typed ? "Save it first: " + quoted(path) + " on the disk is as it was in the last commit" : quoted(path) + " is as it was in the last commit");
        return;
    }
    const std::string program = core::find_program(core::kComparer);
    if (program.empty()) {
        show_error("Plunk is not installed", "Naomi leaves comparing to Plunk, and there is no “" + std::string(core::kComparer) +
                                             "” on the PATH or in ~/.local/bin.");
        return;
    }
    // The old one gets a file of its own, gone when you log out. Its name says which it is.
    const fs::path old = fs::path(g_get_user_runtime_dir()) / "naomi" / "compare" /
                         (state->head.substr(0, 7) + "-" + std::to_string(std::hash<std::string>{}(state->top + "/" + name) % 1000000)) /
                         fs::path(name).filename();
    m_compare_work.start([top = state->top, name, old](const std::function<bool()>& stop) {
        const auto bytes = core::last_version(top, name, stop);
        if (!bytes) return std::string("git could not give the old one: it may only keep a pointer to it.");
        std::string why;
        std::error_code ec;
        fs::create_directories(old.parent_path(), ec);
        if (!core::replace_private_file(old.string(), *bytes, why)) return why;
        fs::permissions(old, fs::perms::owner_read, ec);   // changing history would do nothing
        return std::string();
    }, [this, program, path, old, typed](const std::string& trouble) {
        std::string why = trouble;
        const int pid = why.empty() ? core::launch(core::compare_command(program, old.string(), path), why) : 0;
        if (pid == 0) { show_error("Could not compare " + quoted(path), why); return; }
        if (auto lg = log::get(log::Area::Io)) lg->info("compare '{}' with '{}'", path, old.string());
        say(typed ? "Plunk has it as it is on the disk, without what you haven't saved" : "Handed to Plunk: the last commit's, and yours");
        Glib::signal_child_watch().connect([this, began = std::chrono::steady_clock::now()](GPid, int status) {
            const bool well = WIFEXITED(status) && WEXITSTATUS(status) == 0;
            if (!well && std::chrono::steady_clock::now() - began < std::chrono::seconds(5))
                say("Plunk stopped at once, so it may not take two files the way Naomi gave them");
        }, pid);
    });
}

}  // namespace naomi
