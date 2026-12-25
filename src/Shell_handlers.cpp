#include "Shell.hpp"
#include "AboutWindow.hpp"
#include "Log.hpp"
#include "SettingsWindow.hpp"
#include "ShortcutsDialog.hpp"
#include "core/Recents.hpp"

#include <giomm/asyncresult.h>
#include <giomm/file.h>
#include <glibmm/main.h>
#include <gtkmmconfig.h>
#include <spdlog/version.h>

#include <filesystem>

// Shell_handlers.cpp -- HANDLERS. What a user action does. Anything that would
// drop unsaved text goes through confirm_close or save_all_then first.

namespace fs = std::filesystem;

namespace naomi {

void Shell::open_from_outside(const std::vector<std::string>& args) {  // handler
    for (const auto& arg : args) {
        auto t = core::parse_target(arg, [](const std::string& p) {
            std::error_code ec;
            return fs::exists(p, ec);
        });
        t.path = core::tidy_path(t.path);
        m_waiting.push_back(t);   // a question may be up already: then they wait for its answer
    }
    dialog_done();
}

void Shell::on_new() {  // handler
    show_tab(add_tab());
}

void Shell::on_open() {  // handler
    auto dialog = Gtk::FileDialog::create();
    dialog->set_title("Open files");
    dialog->set_modal(true);
    if (m_tab && !m_tab->doc.path.empty())
        dialog->set_initial_folder(Gio::File::create_for_path(fs::path(m_tab->doc.path).parent_path().string()));
    else if (!m_tree.root().empty()) dialog->set_initial_folder(Gio::File::create_for_path(m_tree.root()));
    ++m_dialogs;
    dialog->open_multiple(*this, [this, dialog](const Glib::RefPtr<Gio::AsyncResult>& result) {
        try {
            for (const auto& file : dialog->open_multiple_finish(result))
                if (!file->get_path().empty()) m_waiting.push_back({core::tidy_path(file->get_path()), 0, 0});
        } catch (const Glib::Error&) {}   // dismissed
        --m_dialogs;
        dialog_done();
    });
}

void Shell::on_save() {  // handler
    if (!m_tab) return;
    if (m_tab->doc.path.empty()) save_as_then(m_tab, [] {});
    else save_to(m_tab, m_tab->doc.path, [] {});
}

void Shell::on_save_as() {  // handler
    if (m_tab) save_as_then(m_tab, [] {});
}

bool Shell::on_close_request() {  // handler: true = not yet
    // Closing from the idle loop: the question is still on its way out, and GTK
    // complains if its parent window goes first.
    const auto quit = [this] {
        m_quitting = true;
        Glib::signal_idle().connect_once([this] { close(); });
    };
    const auto dirty = unsaved();
    if (!m_quitting && !dirty.empty()) {
        if (m_dialogs > 0) return true;
        if (dirty.size() == 1) {
            show_tab(dirty.front());
            confirm_close(dirty.front(), quit);
            return true;
        }
        std::string names;
        for (std::size_t i = 0; i < dirty.size() && i < 8; ++i) names += core::doc_display_name(dirty[i]->doc) + "\n";
        if (dirty.size() > 8) names += "and " + std::to_string(dirty.size() - 8) + " more\n";
        ask("Save changes to " + std::to_string(dirty.size()) + " files?",
            names + "\nYour changes will be lost if you don't save them.", {"Cancel", "Don't Save", "Save All"},
            [this, quit, front = m_tab](int answer) {
                if (answer == 1) quit();
                // Saving goes through the tabs; next time starts on the one you left.
                if (answer == 2) save_all_then([this, quit, front] { show_tab(front); quit(); });
            });
        return true;
    }
    if (ask_about_debug() || ask_about_terminal()) return true;
    save_session();
    end_keeping();
    return false;
}

void Shell::on_recent_open(const std::string& path) {  // handler
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        core::recents_remove(m_recents, path);
        core::save_recents(recents_file(), m_recents);
        paint_recents();
        show_error("“" + fs::path(path).filename().string() + "” is not there any more",
                   "It has been taken off the recent list.");
        return;
    }
    open_target({path, 0, 0});
}

void Shell::on_recent_clear() {  // handler
    m_recents.clear();
    core::save_recents(recents_file(), m_recents);
    paint_recents();
}

void Shell::on_palette(const std::string& id) {  // handler
    std::string title = id;
    for (const auto& p : core::shipped_palettes()) if (p.id == id) title = p.title;
    for (const auto& p : m_palettes.mine())        if (p.id == id) title = p.title;
    core::choices::palette(m_choices, m_desk, id, title);
    paint_palettes();   // the same one again is no step, and still needs its dot
}

void Shell::on_edit_palette() {  // handler
    const std::string id = chosen_palette();
    if (!core::is_shipped(id)) {
        const std::string file = m_palettes.file_of(id);
        if (file.empty()) show_error("There is no palette file called “" + id + "”", "Choose another from the menu.");
        else open_target({file, 0, 0});
        return;
    }
    std::string why;
    const std::string made = m_palettes.copy(id, why);
    if (made.empty()) { show_error("Could not copy the palette", why); return; }
    on_palette(made);
    open_target({m_palettes.file_of(made), 0, 0});
}

void Shell::on_undo_choice(bool redo) {  // handler
    const bool in_tree = get_focus() && get_focus()->is_ancestor(m_tree);
    const auto r = redo ? m_choices.redo() : m_choices.undo();
    if (!r.done) return;
    if (in_tree) m_tree.focus_list();   // its row may be gone, and a tab with it
    if (m_contents.left_unsaved() > 0) paint_tabs();
    if (const auto why = m_files.trouble() + m_contents.trouble(); !why.empty())   // a step is one or the other
        show_error(std::string("Could not ") + (redo ? "redo" : "undo") + " “" + r.label + "”", why);
    else if (m_trouble.empty()) say((redo ? "Redone: " : "Undone: ") + r.label);
}

void Shell::on_shortcuts() {  // handler
    if (!m_shortcuts) m_shortcuts = std::make_unique<ShortcutsDialog>();
    m_shortcuts->show(*this);
}

void Shell::on_settings() {  // handler
    if (!m_settings_window) {
        auto w = std::make_unique<SettingsWindow>(*this, with_tilde(settings_file()));
        w->palette_chosen  = [this](const std::string& id) { on_palette(id); };
        w->font_chosen     = [this](const std::optional<std::string>& name) { core::choices::font(m_choices, m_desk, name); };
        w->show_all_chosen = [this](bool on) { core::choices::show_all(m_choices, m_desk, on); };
        w->check_typing_chosen = [this](bool on) { core::choices::check_typing(m_choices, m_desk, on); };
        w->offer_typing_chosen = [this](bool on) { core::choices::offer_typing(m_choices, m_desk, on); };
        w->on_save_chosen  = [this](const core::Formatter& f, bool on) { on_format_on_save(f, on); };
        w->undo_asked      = [this](bool redo) { on_undo_choice(redo); };
        m_settings_window = std::move(w);
    }
    paint_settings();
    m_settings_window->present();
}

void Shell::on_about() {  // handler
    if (!m_about) {
        core::Versions v;
        v.naomi      = NAOMI_VERSION;
        v.gtk        = core::version_text(gtk_get_major_version(), gtk_get_minor_version(), gtk_get_micro_version());
        v.gtkmm      = core::version_text(GTKMM_MAJOR_VERSION, GTKMM_MINOR_VERSION, GTKMM_MICRO_VERSION);
        v.sourceview = EditorPane::library_version();
        v.webkit     = PreviewPane::library_version();
        v.vte        = TerminalPane::library_version();
        v.pcre2      = core::pcre2_version();
        v.spdlog     = core::version_text(SPDLOG_VER_MAJOR, SPDLOG_VER_MINOR, SPDLOG_VER_PATCH);
        v.json       = core::json_version();
        m_about = std::make_unique<AboutWindow>(*this, v);
    }
    m_about->open();
}

}  // namespace naomi
