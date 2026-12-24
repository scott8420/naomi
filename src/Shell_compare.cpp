#include "Shell.hpp"
#include "Log.hpp"
#include "core/Compare.hpp"
#include "core/Proc.hpp"
#include "core/TextFile.hpp"

#include <glibmm/main.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <utility>

#include <sys/wait.h>

// Shell_compare.cpp -- COMPARING. A file with what it was in the last commit: JSON
// in Plunk, which compares it as a tree and reads nothing else; the rest, and JSON
// that Plunk couldn't take, here, in the text's place in its tab.

namespace fs = std::filesystem;

namespace naomi {

namespace {
std::string in_quotes(const std::string& path) { return "“" + fs::path(path).filename().string() + "”"; }
}  // namespace

void Shell::on_compare(const std::string& path) {  // compare
    if (path.empty()) { say(m_tab ? "Save it first: there is no file to compare yet" : "Open a file to compare it"); return; }
    const auto tab = tab_of(path);
    if (tab && tab->comparing) {
        if (tab != m_tab) { show_tab(tab); return; }
        end_comparison(tab);
        return;
    }
    const auto* state = m_git.of(path);
    if (!state) { say(in_quotes(path) + " is not in a git repository"); return; }
    const std::string name = state->name_then(path);
    if (name.empty()) { say(in_quotes(path) + " is new: the last commit doesn't have it"); return; }
    const bool typed = tab && tab->doc.dirty;
    if (!typed && state->mark(path) == core::GitMark::None) { say(in_quotes(path) + " is as it was in the last commit"); return; }

    const bool json = core::json_name(path) || (tab && tab->pane.language_id() == "json");
    if (json && !typed) { hand_to_plunk(path, *state, name); return; }
    compare_here(path);
    if (json) say("Compared here, for Plunk would not see what you haven't saved");
}

void Shell::hand_to_plunk(const std::string& path, const core::GitState& state, const std::string& name) {  // compare
    if (m_compare_work.running()) return;
    const std::string program = core::find_program(core::kComparer);
    if (program.empty()) {
        compare_here(path);
        say("Compared here: Plunk, which reads JSON better, is not on the PATH or in ~/.local/bin");
        return;
    }
    // The old one gets a file of its own, gone when you log out. Its name says which it is.
    const fs::path old = fs::path(g_get_user_runtime_dir()) / "naomi" / "compare" /
                         (state.head.substr(0, 7) + "-" + std::to_string(std::hash<std::string>{}(state.top + "/" + name) % 1000000)) /
                         fs::path(name).filename();
    m_compare_work.start([top = state.top, name, old, path](const std::function<bool()>& stop) {
        std::string now, why;
        const auto was = core::last_version(top, name, stop);
        if (!was) return std::pair(Handed::NotJson, std::string());   // whatever is wrong is said there
        if (!core::read_bytes(path, now, core::kMaxFileBytes, why)) return std::pair(Handed::Failed, why);
        if (!core::json_bytes(*was) || !core::json_bytes(now)) return std::pair(Handed::NotJson, std::string("Plunk can't read it, for it isn't sound JSON"));
        std::error_code ec;
        fs::create_directories(old.parent_path(), ec);
        if (!core::replace_private_file(old.string(), *was, why)) return std::pair(Handed::Failed, why);
        fs::permissions(old, fs::perms::owner_read, ec);   // changing history would do nothing
        return std::pair(Handed::Yes, std::string());
    }, [this, program, path, old](const std::pair<Handed, std::string>& r) {
        if (r.first == Handed::NotJson) {
            compare_here(path);
            if (!r.second.empty()) say("Compared here. " + r.second);
            return;
        }
        std::string why = r.second;
        const int pid = r.first == Handed::Yes ? core::launch(core::compare_command(program, old.string(), path), why) : 0;
        if (pid == 0) { show_error("Could not compare " + in_quotes(path), why); return; }
        if (auto lg = log::get(log::Area::Io)) lg->info("compare '{}' with '{}'", path, old.string());
        say("Handed to Plunk: the last commit's, and yours");
        Glib::signal_child_watch().connect([this, path, began = std::chrono::steady_clock::now()](GPid, int status) {
            const bool well = WIFEXITED(status) && WEXITSTATUS(status) == 0;
            if (well || std::chrono::steady_clock::now() - began > std::chrono::seconds(5)) return;
            compare_here(path);
            say("Plunk stopped at once, so it is compared here");
        }, pid);
    });
}

void Shell::compare_here(const std::string& path) {  // compare
    auto tab = tab_of(path);
    if (!tab) tab = open_document(path);
    if (!tab) return;   // it has been said why
    show_tab(tab);
    if (tab->asleep || tab->comparing) return;
    tab->comparing = true;
    mark_lines();       // the same work as the margin's, and then show_comparison
}

// Now, and whenever either side changes: a save, a commit, the disk.
void Shell::show_comparison(const TabPtr& tab, const std::shared_ptr<const core::Comparison>& c) {  // compare
    const bool first = !tab->compare;
    if (first) {
        tab->compare = std::make_unique<ComparePane>("shell.tab." + std::to_string(tab->number) + ".compare");
        const std::weak_ptr weak(tab);   // from the idle loop: it takes the button that was clicked with it
        const auto back = [this, weak](int line) {
            Glib::signal_idle().connect_once([this, weak, line] {
                const auto alive = weak.lock();
                if (!alive || !alive->comparing) return;
                end_comparison(alive);
                if (line > 0) alive->pane.go_to(line, 1);
            });
        };
        tab->compare->on_closed = [back] { back(0); };
        tab->compare->on_edit = back;
        tab->compare->on_zoom = [this](int by) { on_zoom(by); };
    }
    const auto* state = m_git.of(tab->doc.path);
    const std::string note = !c->changes.empty() ? core::format_change(tab->last_commit_format, tab->format)
                           : core::format_change(tab->last_commit_format, tab->format).empty() ? "The text is as it was in the last commit"
                           : "The text is the same. " + core::format_change(tab->last_commit_format, tab->format);
    tab->compare->set_titles("Last commit" + (state ? "  ·  " + state->head.substr(0, 7) : ""), tab->doc.dirty ? "Now, not saved yet" : "Now", note);
    tab->compare->show(c, {tab->doc.path, tab->pane.chosen_language(),
                           tab->pane.plain() || core::longest_line(*tab->last_commit) > core::kLongLine});
    if (!first) return;
    tab->page.append(*tab->compare);
    tab->pane.set_visible(false);
    if (tab != m_tab) return;
    m_go.set_visible(false);
    m_find.shut();
    follow_preview();
    update_status();
    tab->focus_text();
}

void Shell::no_comparison(const TabPtr& tab, const std::string& why) {  // compare
    end_comparison(tab);
    show_error("Could not compare " + in_quotes(tab->doc.path), why);
}

void Shell::end_comparison(const TabPtr& tab) {  // compare
    if (!tab->comparing) return;
    tab->comparing = false;
    if (!tab->compare) return;   // it hadn't come yet
    tab->pane.set_visible(true);
    if (tab == m_tab) tab->pane.focus_text();   // before the one that has it goes
    tab->page.remove(*tab->compare);
    tab->compare.reset();
    if (tab != m_tab) return;
    follow_preview();
    update_status();
}

}  // namespace naomi
