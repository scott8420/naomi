#include "Shell.hpp"
#include "AboutWindow.hpp"
#include "Log.hpp"
#include "ShortcutsDialog.hpp"
#include "core/Recents.hpp"

#include <giomm/asyncresult.h>
#include <giomm/file.h>
#include <glibmm/main.h>

#include <filesystem>

// Shell_handlers.cpp -- HANDLERS. What a user action does. Anything that would
// replace or drop the text goes through confirm_discard first.

namespace fs = std::filesystem;

namespace naomi {

void Shell::open_from_outside(const std::vector<std::string>& args) {  // handler
    if (args.empty()) return;
    auto t = core::parse_target(args.front(), [](const std::string& p) {
        std::error_code ec;
        return fs::exists(p, ec);
    });
    t.path = core::tidy_path(t.path);
    // A question is already up: this file waits for its answer.
    if (m_dialogs > 0) m_waiting = t;
    else open_target(t);
    if (args.size() > 1) say("One file at a time for now: opened the first of " + std::to_string(args.size()));
}

void Shell::on_new() {  // handler
    confirm_discard([this] {
        m_doc = {true, "", false};
        m_format = {};
        m_stamp = {};
        m_editor.load("", "", false);
        set_closed(false);
    });
}

void Shell::on_open() {  // handler
    // The file first, "Save changes?" after: backing out of the file dialog
    // must leave everything as it was.
    auto dialog = Gtk::FileDialog::create();
    dialog->set_title("Open a file");
    dialog->set_modal(true);
    if (!m_doc.path.empty())
        dialog->set_initial_folder(Gio::File::create_for_path(fs::path(m_doc.path).parent_path().string()));
    ++m_dialogs;
    dialog->open(*this, [this, dialog](const Glib::RefPtr<Gio::AsyncResult>& result) {
        std::string path;
        try {
            if (auto file = dialog->open_finish(result)) path = file->get_path();
        } catch (const Glib::Error&) {}   // dismissed
        --m_dialogs;
        if (!path.empty()) open_target({core::tidy_path(path), 0, 0});
        dialog_done();
    });
}

void Shell::on_save() {  // handler
    if (!m_doc.open) return;
    if (m_doc.path.empty()) save_as_then([] {});
    else save_to(m_doc.path, [] {});
}

void Shell::on_save_as() {  // handler
    if (m_doc.open) save_as_then([] {});
}

void Shell::on_close() {  // handler
    if (!m_doc.open) return;
    confirm_discard([this] {
        m_doc = {};
        m_format = {};
        m_stamp = {};
        m_editor.load("", "", false);
        set_closed(true);
    });
}

bool Shell::on_close_request() {  // handler: true = not yet
    if (m_quitting || !m_doc.open || !m_doc.dirty) return false;
    // Closing from the idle loop: the question is still on its way out here, and
    // GTK complains if its parent window goes first.
    if (m_dialogs == 0) confirm_discard([this] {
        m_quitting = true;
        Glib::signal_idle().connect_once([this] { close(); });
    });
    return true;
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
    core::choices::palette(m_choices, m_settings, id, title);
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
    // Asked first: "Cancel" must not leave a copy behind.
    confirm_discard([this, id] {
        std::string why;
        const std::string made = m_palettes.copy(id, why);
        if (made.empty()) { show_error("Could not copy the palette", why); return; }
        on_palette(made);
        if (open_document(m_palettes.file_of(made))) m_editor.focus_text();
    });
}

void Shell::on_undo_choice(bool redo) {  // handler
    const auto r = redo ? m_choices.redo() : m_choices.undo();
    if (r.done && m_trouble.empty()) say((redo ? "Redone: " : "Undone: ") + r.label);
}

void Shell::on_shortcuts() {  // handler
    if (!m_shortcuts) m_shortcuts = std::make_unique<ShortcutsDialog>();
    m_shortcuts->show(*this);
}

void Shell::on_about() {  // handler
    if (!m_about) m_about = std::make_unique<AboutWindow>(*this);
    m_about->present();
}

}  // namespace naomi
