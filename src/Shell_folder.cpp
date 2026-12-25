#include "Shell.hpp"
#include "core/OpenTarget.hpp"
#include "core/Recents.hpp"

#include <algorithm>
#include <filesystem>

// Shell_folder.cpp -- THE FOLDER. Opening one, quick open, and what follows
// when a file is renamed or trashed. The verbs are core/Choices', called from
// bind_folder.

namespace fs = std::filesystem;

namespace naomi {

void Shell::on_open_folder() {  // folder
    ask_folder("Open a folder", m_tree.root().empty() ? "" : fs::path(m_tree.root()).parent_path().string(),
               [this](const std::string& path) { open_folder(path); });
}

void Shell::open_folder(const std::string& given) {  // folder: the tabs stay, unless they are a project's
    std::error_code ec;
    const auto real = fs::canonical(given, ec);   // one folder, one name: the tabs' paths are real ones too
    const std::string path = ec ? given : real.string();
    const auto open = [this, path] {
        show_folder(path);
        note_recent(path);
    };
    if (!m_project_file.empty() && path != m_tree.root()) leave_then(open);
    else open();
}

void Shell::show_folder(const std::string& path, const std::vector<std::string>& expanded) {  // folder
    if (path != m_tree.root()) {
        m_tree.open(path, expanded.empty() ? std::vector{core::find_layout(path).code} : expanded);   // of a project, the code is what you came for
        m_search.clear();
    }
    find_project();
    show_tree(true);
    if (m_tab) m_tree.select(m_tab->doc.path);
    paint_project();
    session_changed();
}

void Shell::on_close_folder() {  // folder: the tabs stay, unless they are a project's
    if (!m_project_file.empty()) { on_close_project(); return; }
    shut_folder();
    focus_text();
}

void Shell::shut_folder() {  // folder
    m_tree.open("");
    m_search.clear();
    find_project();
    if (!m_build.running() && !m_dap && !m_terminal.get_visible()) show_below(nullptr);
    m_tree_blank = true;   // until F9, or the next one
    show_tree(true);
    paint_project();
}

void Shell::show_tree(bool shown) {  // folder
    const bool any = !m_tree.root().empty();
    m_tree_blank = m_tree_blank && shown && !any;
    const bool there = any || m_tree_blank;
    const bool had = m_tree.get_visible() && get_focus() && get_focus()->is_ancestor(m_tree);
    m_act_tree->change_state(shown);
    m_tree.set_visible(there && shown);
    m_act_tree->set_enabled(there);
    m_tree_button.set_visible(there);
    for (const char* name : {"close-folder", "focus-tree", "show-all"})
        if (auto a = std::dynamic_pointer_cast<Gio::SimpleAction>(lookup_action(name))) a->set_enabled(any);
    if (had && !m_tree.get_visible()) focus_text();
    session_changed();
}

void Shell::on_focus_tree() {  // folder
    show_tree(true);
    m_tree.focus_list();
}

void Shell::on_paper(const core::Paper& paper) {  // folder: a tab, with its page beside it
    if (m_tree.root().empty()) { say("Open the project's folder first (Ctrl+Shift+O)"); return; }
    const std::string path = core::find_paper(m_tree.root(), paper);
    if (path.empty()) { say("This project has no " + paper.file); return; }
    open_target({core::tidy_path(path), 0, 0});
    if (!m_tab || m_tab->doc.path != core::tidy_path(path)) return;   // it has been said why
    m_tab->reading = true;
    follow_preview();
    session_changed();
}

void Shell::on_quick_open() {  // folder
    std::vector<std::string> files;   // what you had last, but not what you are looking at
    std::error_code ec;
    const std::string here = m_tab ? m_tab->doc.path : "";
    for (const auto& p : m_recents) if (p != here && !fs::is_directory(p, ec)) files.push_back(p);
    for (const auto& t : m_tabs)
        if (t->doc.path != here && !t->doc.path.empty() && std::find(files.begin(), files.end(), t->doc.path) == files.end())
            files.push_back(t->doc.path);
    m_quick.start(m_tree.root(), show_all(), files);
}

bool Shell::show_all() const {  // folder
    return m_settings.get(core::choices::kShowAll) == "yes";
}

void Shell::after_file_verb(bool kept) {  // folder
    const auto why = m_files.trouble();
    if (!kept && !why.empty()) show_error("That could not be done", why);
}

// Every new, rename, duplicate and Trash ends here, and so does its undo.
void Shell::on_file_moved(const std::string& from, const std::string& to) {  // folder
    const std::string was = core::tidy_path(from), now = core::tidy_path(to);
    if (!from.empty()) {
        const auto tabs = m_tabs;   // a copy: some may go
        m_languages.moved(was, now);
        save_languages();
        m_plan.moved(was, now);
        m_plan_due = true;
        for (const auto& t : tabs) {
            if (t->doc.path.empty() || !core::is_inside(t->doc.path, was)) continue;
            if (to.empty()) {
                // In the Trash. Unsaved text stays, and saving puts the file back.
                if (!t->doc.dirty) drop_tab(t);
                continue;
            }
            m_trail.moved(t->doc.path, core::moved_path(t->doc.path, was, now));
            t->doc.path = core::moved_path(t->doc.path, was, now);
            t->keep_due = true;
            keep_soon();
            if (!t->asleep) t->watch.follow(t->doc.path);
            if (!t->asleep) dress(*t);
        }
        for (auto& c : m_closed) if (!to.empty()) c.path = core::moved_path(c.path, was, now);
        for (auto& p : m_recents) if (!to.empty()) p = core::moved_path(p, was, now);
        if (to.empty()) std::erase_if(m_recents, [&](const std::string& p) { return core::is_inside(p, was); });
        core::save_recents(recents_file(), m_recents);
        paint_recents();
        paint_tabs();
        follow_preview();
        follow_help();
    }
    if (!from.empty() && !to.empty() && !m_project_file.empty()) {
        m_project_file = core::moved_path(m_project_file, was, now);
        paint_project();
        paint_settings();
    }
    if (!from.empty() && !to.empty() && !m_info_of.empty()) m_info_of = core::moved_path(m_info_of, from, to);
    if (!from.empty() && !to.empty()) m_tree.moved(from, to);
    else m_tree.refresh();
    m_git.soon();
    info_soon();
    session_changed();
}

}  // namespace naomi
