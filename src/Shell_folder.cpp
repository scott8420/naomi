#include "Shell.hpp"
#include "core/OpenTarget.hpp"
#include "core/Recents.hpp"

#include <giomm/asyncresult.h>
#include <giomm/file.h>

#include <algorithm>
#include <filesystem>

// Shell_folder.cpp -- THE FOLDER. Opening one, quick open, and what follows
// when a file is renamed or trashed. The verbs are core/Choices', called from
// bind_folder.

namespace fs = std::filesystem;

namespace naomi {

void Shell::on_open_folder() {  // folder
    auto dialog = Gtk::FileDialog::create();
    dialog->set_title("Open a folder");
    dialog->set_modal(true);
    if (!m_tree.root().empty())
        dialog->set_initial_folder(Gio::File::create_for_path(fs::path(m_tree.root()).parent_path().string()));
    ++m_dialogs;
    dialog->select_folder(*this, [this, dialog](const Glib::RefPtr<Gio::AsyncResult>& result) {
        std::string path;
        try {
            if (auto file = dialog->select_folder_finish(result)) path = file->get_path();
        } catch (const Glib::Error&) {}   // dismissed
        --m_dialogs;
        if (!path.empty()) open_folder(path);
        dialog_done();
    });
}

void Shell::open_folder(const std::string& given) {  // folder: the tabs stay
    std::error_code ec;
    const auto real = fs::canonical(given, ec);   // one folder, one name: the tabs' paths are real ones too
    const std::string path = ec ? given : real.string();
    if (path != m_tree.root()) {
        m_tree.open(path, {core::find_layout(path).code});   // of a project, the code is what you came for
        m_search.clear();
    }
    find_project();
    show_tree(true);
    if (m_tab) m_tree.select(m_tab->doc.path);
    note_recent(path);
    session_changed();
}

void Shell::on_close_folder() {  // folder: the tabs stay
    m_tree.open("");
    m_search.clear();
    find_project();
    if (!m_build.running() && !m_dap && !m_terminal.get_visible()) show_below(nullptr);
    show_tree(true);   // for the next one
    focus_text();
    session_changed();
}

void Shell::show_tree(bool shown) {  // folder
    const bool any = !m_tree.root().empty();
    const bool had = m_tree.get_visible() && get_focus() && get_focus()->is_ancestor(m_tree);
    m_act_tree->change_state(shown);
    m_tree.set_visible(any && shown);
    m_act_tree->set_enabled(any);
    m_tree_button.set_visible(any);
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
    if (!from.empty() && !to.empty() && !m_info_of.empty()) m_info_of = core::moved_path(m_info_of, from, to);
    if (!from.empty() && !to.empty()) m_tree.moved(from, to);
    else m_tree.refresh();
    m_git.soon();
    info_soon();
    session_changed();
}

}  // namespace naomi
