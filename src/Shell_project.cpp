#include "Shell.hpp"
#include "Log.hpp"
#include "core/OpenTarget.hpp"

#include <giomm/asyncresult.h>
#include <giomm/file.h>
#include <glibmm/main.h>

#include <algorithm>
#include <filesystem>
#include <utility>

// Shell_project.cpp -- PROJECTS. A name.naomi and the window: making one, opening it
// in place of what is there, saving it, closing it. What is in the file is
// core/ProjectFile; whose setting counts is core/Settings.
//
// A choice made while one is open is written at once. The tabs and their places are
// written by Save Project, and when it is closed or Naomi quits.

namespace fs = std::filesystem;

namespace naomi {

namespace {
std::string named(const std::string& file) { return "“" + core::project_title(file) + "”"; }
bool there(const std::string& path) { std::error_code ec; return fs::exists(path, ec); }
std::string real(const std::string& path) {
    std::error_code ec;
    const auto r = fs::canonical(path, ec);
    return ec ? path : r.string();
}
}  // namespace

// ── The verbs ──────────────────────────────────────────────────────────────

void Shell::on_new_project() {  // project
    if (m_dialogs > 0) return;
    ask_folder("New project: the folder it starts in", m_tree.root(), [this](const std::string& folder) {
        // From the idle loop: the first dialog is still on its way out.
        Glib::signal_idle().connect_once([this, folder] { make_project(folder); });
    });
}

void Shell::on_open_project() {  // project
    if (m_dialogs > 0) return;
    auto dialog = Gtk::FileDialog::create();
    dialog->set_title("Open a project");
    dialog->set_modal(true);
    auto only = Gtk::FileFilter::create();
    only->set_name("Naomi projects");
    only->add_pattern(std::string("*") + core::kProjectEnding);
    dialog->set_default_filter(only);
    const std::string near = !m_project_file.empty() ? m_project_file : m_tree.root();
    if (!near.empty()) dialog->set_initial_folder(Gio::File::create_for_path(m_project_file.empty() ? near : fs::path(near).parent_path().string()));
    ++m_dialogs;
    dialog->open(*this, [this, dialog](const Glib::RefPtr<Gio::AsyncResult>& result) {
        std::string path;
        try {
            if (auto file = dialog->open_finish(result)) path = file->get_path();
        } catch (const Glib::Error&) {}   // dismissed
        --m_dialogs;
        if (!path.empty()) open_project(core::tidy_path(path));
        dialog_done();
    });
}

void Shell::on_save_project() {  // project
    if (m_dialogs > 0) return;
    if (m_project_file.empty()) {
        if (m_tree.root().empty()) say("Open the project's folder first (Ctrl+Shift+O), or make a new project (Ctrl+Shift+N)");
        else make_project(m_tree.root());
        return;
    }
    std::string why;
    if (save_project(why)) say("Project " + named(m_project_file) + " saved, with its tabs");
    else show_error("Could not save the project " + named(m_project_file), why);
}

void Shell::on_close_project() {  // project: an empty tree, and your own settings
    if (m_project_file.empty()) return;
    leave_then([this, name = named(m_project_file)] {
        shut_folder();
        focus_text();
        say("Project " + name + " closed");
    });
}

// ── Making one ─────────────────────────────────────────────────────────────

void Shell::ask_folder(const std::string& title, const std::string& start, std::function<void(const std::string&)> then) {  // project
    auto dialog = Gtk::FileDialog::create();
    dialog->set_title(title);
    dialog->set_modal(true);
    if (!start.empty() && there(start)) dialog->set_initial_folder(Gio::File::create_for_path(start));
    ++m_dialogs;
    dialog->select_folder(*this, [this, dialog, then](const Glib::RefPtr<Gio::AsyncResult>& result) {
        std::string path;
        try {
            if (auto file = dialog->select_folder_finish(result)) path = file->get_path();
        } catch (const Glib::Error&) {}   // dismissed
        --m_dialogs;
        std::error_code ec;
        if (fs::is_directory(path, ec)) then(path);
        else if (!path.empty()) show_error("There is no folder “" + fs::path(path).filename().string() + "”", path);   // typed, and GTK lets it through
        dialog_done();
    });
}

void Shell::make_project(const std::string& given) {  // project
    if (m_dialogs > 0) return;
    const std::string folder = real(given);
    const auto make = [this, folder](const std::string& file) {
        if (file == m_project_file) {
            show_error(named(file) + " is the project you have open", "Choose another name for the new one.");
            return;
        }
        // The folder that is open already, without a project: this is what it becomes, tabs and all.
        const bool here = m_project_file.empty() && folder == m_tree.root();
        core::ProjectFile p;
        if (here) p = project_now();
        p.folder = folder;
        std::string why;
        if (!core::make_project_file(file, p, why)) {
            show_error("Could not make the project " + named(file), why);
            return;
        }
        if (auto lg = log::get(log::Area::Io)) lg->info("project '{}' made, for '{}'", file, folder);
        if (!here) { open_project(file); return; }
        m_project_file = file;
        m_settings.open_own({});
        note_recent(file);
        find_project();
        paint_project();
        paint_settings();
        save_session();
        say("This is the project " + named(file) + " now. What you change in Settings is for it alone");
    };

    auto dialog = Gtk::FileDialog::create();
    dialog->set_title("Where to keep the project");
    dialog->set_modal(true);
    dialog->set_initial_folder(Gio::File::create_for_path(folder));
    dialog->set_initial_name(core::project_file_name(folder));
    ++m_dialogs;
    dialog->save(*this, [this, dialog, make](const Glib::RefPtr<Gio::AsyncResult>& result) {
        std::string typed;
        try {
            if (auto file = dialog->save_finish(result)) typed = file->get_path();
        } catch (const Glib::Error&) {}   // dismissed
        --m_dialogs;
        if (!typed.empty()) {
            const std::string file = core::with_project_ending(core::tidy_path(typed));
            // The dialog asked about the name that was typed, not about this one.
            if (!typed.ends_with(core::kProjectEnding) && there(file))
                ask(named(file) + " is there already", "Replace " + file + "?", {"Cancel", "Replace"}, [make, file](int answer) { if (answer == 1) make(file); });
            else make(file);
        }
        dialog_done();
    });
}

// ── Opening ────────────────────────────────────────────────────────────────

void Shell::open_project(const std::string& file) {  // project
    if (file == m_project_file) { show_tree(true); say("Project " + named(file) + " is open already"); return; }
    core::ProjectFile p;
    std::string why;
    if (!core::load_project_file(file, p, why)) {
        core::TextFile text;
        std::string no;
        const bool shown = core::read_text_file(file, text, no);
        if (shown) {
            auto tab = tab_of(file);
            if (!tab) tab = open_document(file);
            if (tab) show_tab(tab);
        }
        show_error("Could not open the project " + named(file), why + (shown ? " It is here as text, so that you can mend it." : ""));
        return;
    }
    std::error_code ec;
    if (!fs::is_directory(p.folder, ec)) {
        ask("The folder of " + named(file) + " is not there", p.folder + "\n\nIf it has moved, say where it is now.", {"Cancel", "Choose the Folder…"},
            [this, file, p](int answer) {
                if (answer != 1) return;
                ask_folder("The folder of " + named(file), fs::path(file).parent_path().string(), [this, file, p](const std::string& now) {
                    core::ProjectFile q = p;
                    q.folder = real(now);
                    for (auto& t : q.tabs) t.path = core::moved_path(t.path, p.folder, q.folder);
                    for (auto& e : q.expanded) e = core::moved_path(e, p.folder, q.folder);
                    leave_then([this, file, q] {
                        enter_project(file, q);
                        std::string trouble;
                        if (!save_project(trouble)) show_error("Could not save the project " + named(file), trouble);
                    });
                });
            });
        return;
    }
    p.folder = real(p.folder);
    leave_then([this, file, p] { enter_project(file, p); });
}

void Shell::enter_project(const std::string& file, const core::ProjectFile& p) {  // project: nothing else is open
    m_project_file = file;
    m_settings.open_own(p.settings);
    wear_settings();
    show_folder(p.folder, p.expanded);
    std::vector<std::string> gone;
    m_restoring = true;
    const int active = put_tabs(p.tabs, p.active, gone);
    m_restoring = false;
    note_recent(file);
    paint_project();
    if (!m_tabs.empty()) show_tab(m_tabs[static_cast<std::size_t>(std::max(active, 0))]);
    else { on_shown(0); focus_text(); }
    if (auto lg = log::get(log::Area::Io)) lg->info("project '{}' opened: {} tabs", file, m_tabs.size());
    say("Project " + named(file) + (gone.empty() ? "" : ". Not there any more: “" + fs::path(gone.front()).filename().string() + "”" +
        (gone.size() > 1 ? " and " + std::to_string(gone.size() - 1) + " more" : "")));
    save_session();
}

// ── Leaving ────────────────────────────────────────────────────────────────

void Shell::leave_then(Then then) {  // project
    if (m_dialogs > 0) return;
    ask_unsaved_then([this, then] {
        keep_project();
        // Each goes without the next being read, only to go too.
        m_restoring = true;
        while (!m_tabs.empty()) drop_tab(m_tabs.back());
        m_restoring = false;
        on_shown(0);
        if (!m_project_file.empty()) {
            note_recent(m_project_file);   // first in the list, to come back to
            m_project_file.clear();
            m_settings.close_own();
            wear_settings();
        }
        m_choices.clear();   // its steps are about what is shut now
        paint_project();
        then();
    });
}

// ── Saving ─────────────────────────────────────────────────────────────────

core::ProjectFile Shell::project_now() const {  // project
    core::ProjectFile p;
    p.folder = m_tree.root();
    p.settings = m_settings.own();
    p.tabs = tabs_now(p.active);
    p.expanded = m_tree.expanded();
    return p;
}

bool Shell::save_project(std::string& why) {  // project
    const bool ok = core::save_project_file(m_project_file, project_now(), m_settings.own_chosen(), why);
    if (auto lg = log::get(log::Area::Io)) lg->info("project '{}': {}", m_project_file, ok ? "saved" : why);
    return ok;
}

void Shell::keep_project() {  // project
    std::string why;
    if (!m_project_file.empty() && there(m_project_file)) save_project(why);
}

void Shell::project_saved(const std::string& path) {  // project
    if (path != m_project_file || path.empty()) return;
    core::ProjectFile p;
    std::string why;
    if (!core::load_project_file(path, p, why)) { say("Saved, but it is no project any more. " + why); return; }
    m_settings.open_own(p.settings);
    wear_settings();
    find_project();
    say("Saved, and its settings are in use");
}

// ── Whose settings ─────────────────────────────────────────────────────────

void Shell::wear_settings() {  // project
    m_palettes.wear(chosen_palette());
    wear_font();
    wear_wrap();
    m_act_show_all->change_state(show_all());
    m_tree.show_all(show_all());
    m_act_check->change_state(checks_typing());
    follow_help();
    check_rules();
    paint_palettes();
    paint_choices();
    paint_format();
    paint_settings();
}

void Shell::on_setting(const std::string& id) {  // project: do it, then remember it
    if (id == core::choices::kPalette) m_palettes.wear(chosen_palette());
    if (id == core::choices::kShowAll) {
        m_act_show_all->change_state(show_all());
        m_tree.show_all(show_all());
    }
    if (id == core::choices::kFont) wear_font();
    if (id == core::choices::kWrap) wear_wrap();
    if (id == core::choices::kIndent) check_rules();
    if (id == core::choices::kBuild) find_project();
    if (id == core::choices::kCheckTyping) {
        m_act_check->change_state(checks_typing());
        follow_help();
    }
    if (id == core::choices::kOfferTyping) follow_help();
    paint_format();
    paint_settings();
    std::string why;
    if (!m_project_file.empty()) {
        if (!there(m_project_file)) say("The project's file is gone, so this is not kept: Save Project makes it again");
        else if (!save_project(why)) say("Your choice could not be saved in the project. " + why);
    } else if (!m_settings.save(settings_file(), why)) say("Your choice could not be saved: " + why);
    paint_palettes();
}

void Shell::paint_project() {  // project
    const bool open = !m_project_file.empty();
    m_act_close_project->set_enabled(open);
    m_act_save_project->set_enabled(open || !m_tree.root().empty());
    update_title();
}

}  // namespace naomi
