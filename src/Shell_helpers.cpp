#include "Shell.hpp"
#include "Log.hpp"
#include "core/Recents.hpp"

#include <giomm/asyncresult.h>
#include <giomm/file.h>
#include <giomm/menuitem.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>
#include <glibmm/variant.h>
#include <gtkmm/alertdialog.h>

#include <filesystem>
#include <utility>

#include <unistd.h>

// Shell_helpers.cpp -- HELPERS. What the handlers share: opening, saving,
// asking, and painting the title, the status line and the recents.

namespace fs = std::filesystem;

namespace naomi {

namespace {
std::string quoted(const std::string& path) { return "“" + fs::path(path).filename().string() + "”"; }

std::string with_tilde(const std::string& path) {
    const std::string home = Glib::get_home_dir();
    return !home.empty() && path.starts_with(home + "/") ? "~" + path.substr(home.size()) : path;
}

// Menu labels read _ as "underline the next letter".
std::string menu_label(const std::string& s) {
    std::string out;
    for (const char c : s) out += c == '_' ? std::string("__") : std::string(1, c);
    return out;
}
}  // namespace

// ── Opening ────────────────────────────────────────────────────────────────

void Shell::open_target(const core::OpenTarget& t) {  // helper
    const auto go = [this, t] {
        if (t.line > 0) m_editor.go_to(t.line, t.column);
        m_editor.focus_text();
    };
    if (m_doc.open && m_doc.path == t.path) { go(); return; }   // already here: just go to the line
    confirm_discard([this, t, go] { if (open_document(t.path)) go(); });
}

bool Shell::open_document(const std::string& path) {  // helper
    core::TextFile file;
    std::string why, note;
    std::error_code ec;
    const bool fresh = !fs::exists(path, ec) && !ec && fs::is_directory(fs::path(path).parent_path(), ec);
    if (fresh) {
        note = "New file: it is made when you save";
    } else if (!core::read_text_file(path, file, why)) {
        if (auto lg = log::get(log::Area::Io)) lg->warn("open '{}': {}", path, why);
        show_error("Could not open " + quoted(path), why);
        return false;
    }

    const bool plain = core::longest_line(file.text) > core::kLongLine;
    if (plain) note = "Very long lines: colouring is off for this file";
    else if (!fresh && ::access(path.c_str(), W_OK) != 0) note = "This file is read-only: Save As keeps your changes elsewhere";
    else if (file.format.eol == core::Eol::Mixed) note = "This file mixes line endings: each line keeps its own";

    m_doc = {true, path, false};
    m_format = file.format;
    m_stamp = file.stamp;
    m_editor.load(file.text, path, plain);
    if (!fresh) note_recent(path);
    set_closed(false);
    if (!note.empty()) say(note);
    if (auto lg = log::get(log::Area::Io))
        lg->info("opened '{}': {} bytes, {}, {}, {}", path, m_stamp.size, m_editor.language(),
                 core::encoding_name(m_format.encoding), core::eol_name(m_format.eol));
    return true;
}

// ── Saving ─────────────────────────────────────────────────────────────────

void Shell::save_to(const std::string& path, Then then, bool overwrite) {  // helper
    // Another name (Save As) has no earlier copy to compare with, and the file
    // dialog has already asked about replacing.
    const bool same = path == m_doc.path;
    std::string why;
    core::Stamp now;
    const auto r = core::write_text_file(path, m_editor.text(), m_format, same && !overwrite ? &m_stamp : nullptr, now, why);
    if (auto lg = log::get(log::Area::Io))
        lg->info("save '{}': {}", path, r == core::Save::Ok ? "ok" : why);

    switch (r) {
        case core::Save::Ok:
            m_doc.path = path;
            m_stamp = now;
            if (!same) m_editor.set_language_for(path);
            m_editor.set_saved();
            note_recent(path);
            update_title();
            say("Saved");
            then();
            return;
        case core::Save::ChangedOnDisk: {
            std::error_code ec;
            const bool gone = !fs::exists(path, ec);
            ask(quoted(path) + (gone ? " is gone from the disk" : " changed on disk"),
                gone ? "It was deleted or moved after you opened it. Saving puts it back."
                     : m_stamp.exists ? "Something else wrote to it after you opened it. Overwriting loses those changes."
                                      : "It appeared after you started. Overwriting loses what is in it.",
                {"Cancel", "Save As…", gone ? "Save" : "Overwrite"}, [this, path, then](int answer) {
                    if (answer == 1) save_as_then(then);
                    if (answer == 2) save_to(path, then, true);
                });
            return;
        }
        case core::Save::CannotEncode:
            ask("Save " + quoted(path) + " as UTF-8?", why + " UTF-8 can hold every character.",
                {"Cancel", "Save as UTF-8"}, [this, path, then, overwrite](int answer) {
                    if (answer != 1) return;
                    m_format.encoding = core::Encoding::Utf8;
                    m_format.bom = false;
                    save_to(path, then, overwrite);
                });
            return;
        case core::Save::Failed:
            show_error("Could not save " + quoted(path), why + " Your text is still here.");
            return;
    }
}

void Shell::save_as_then(Then then) {  // helper
    auto dialog = Gtk::FileDialog::create();
    dialog->set_title("Save as");
    dialog->set_modal(true);
    if (m_doc.path.empty()) dialog->set_initial_name("Untitled.txt");
    else {
        const fs::path p(m_doc.path);
        dialog->set_initial_folder(Gio::File::create_for_path(p.parent_path().string()));
        dialog->set_initial_name(p.filename().string());
    }
    ++m_dialogs;
    dialog->save(*this, [this, dialog, then](const Glib::RefPtr<Gio::AsyncResult>& result) {
        std::string path;
        try {
            if (auto file = dialog->save_finish(result)) path = file->get_path();
        } catch (const Glib::Error&) {}   // dismissed
        --m_dialogs;
        if (!path.empty()) save_to(core::tidy_path(path), then);
        dialog_done();
    });
}

// ── Asking ─────────────────────────────────────────────────────────────────

// `then` runs once it is safe: nothing unsaved, or saved, or told not to.
void Shell::confirm_discard(Then then) {  // helper
    if (!m_doc.open || !m_doc.dirty) { then(); return; }
    ask("Save changes to “" + core::doc_display_name(m_doc) + "”?",
        "Your changes will be lost if you don't save them.",
        {"Cancel", "Don't Save", "Save"}, [this, then](int answer) {
            // Not marked clean on "Don't Save": if what comes next fails, the
            // text is still here and still unsaved.
            if (answer == 1) then();
            if (answer != 2) return;
            if (m_doc.path.empty()) save_as_then(then);
            else save_to(m_doc.path, then);
        });
}

void Shell::ask(const std::string& heading, const std::string& detail,
                const std::vector<Glib::ustring>& buttons, std::function<void(int)> answer) {  // helper
    auto dialog = Gtk::AlertDialog::create(heading);
    dialog->set_detail(detail);
    dialog->set_buttons(buttons);
    dialog->set_cancel_button(0);
    dialog->set_modal(true);
    ++m_dialogs;
    dialog->choose(*this, [this, dialog, answer](const Glib::RefPtr<Gio::AsyncResult>& result) {
        int n = 0;
        try { n = dialog->choose_finish(result); } catch (const Glib::Error&) {}
        --m_dialogs;
        answer(n);
        dialog_done();
    });
}

void Shell::show_error(const std::string& heading, const std::string& detail) {  // helper
    ask(heading, detail, {"OK"}, [](int) {});
}

void Shell::dialog_done() {  // helper
    if (m_dialogs > 0 || m_waiting.path.empty() || m_quitting) return;
    const auto t = std::exchange(m_waiting, {});
    open_target(t);
}

// ── Painting ───────────────────────────────────────────────────────────────

void Shell::set_closed(bool closed) {  // helper
    m_stack.set_visible_child(closed ? "welcome" : "editor");
    m_save_button.set_visible(!closed);
    for (const auto& name : core::doc_actions())
        if (auto a = std::dynamic_pointer_cast<Gio::SimpleAction>(lookup_action(name))) a->set_enabled(!closed);
    m_say_timer.disconnect();
    m_said.clear();
    if (closed) m_welcome.focus_first();
    else m_editor.focus_text();
    update_title();
    update_status();
}

void Shell::say(const std::string& message) {  // helper
    m_said = message;
    update_status();
    m_say_timer.disconnect();
    m_say_timer = Glib::signal_timeout().connect([this] {
        m_said.clear();
        update_status();
        return false;
    }, 6000);
}

void Shell::update_title() {  // helper
    set_title(core::window_title("Naomi", m_doc));
}

void Shell::update_status() {  // helper
    // The welcome page has no status line unless there is something to say.
    const std::string& message = !m_said.empty() ? m_said : m_trouble;
    m_status.set_visible(m_doc.open || !message.empty());
    m_status_right.set_visible(m_doc.open);
    m_status_left.set_text(!message.empty() ? message : m_doc.path.empty() ? "Not saved yet" : with_tilde(m_doc.path));
    m_status_left.set_ellipsize(message.empty() ? Pango::EllipsizeMode::MIDDLE : Pango::EllipsizeMode::END);
    m_status_left.set_tooltip_text(message);
    if (message.empty() || message != m_trouble) m_status_left.remove_css_class("trouble");
    else m_status_left.add_css_class("trouble");
    if (!m_doc.open) return;
    m_status_right.set_text("Line " + std::to_string(m_editor.line()) + ", Col " + std::to_string(m_editor.column()) +
                            "   ·   " + m_editor.language() + "   ·   " + core::encoding_name(m_format.encoding) +
                            (m_format.bom ? " BOM" : "") + "   ·   " + core::eol_name(m_format.eol));
}

void Shell::update_undo() {  // helper
    if (m_act_undo) m_act_undo->set_enabled(m_editor.can_undo());
    if (m_act_redo) m_act_redo->set_enabled(m_editor.can_redo());
}

std::string Shell::recents_file() const {  // helper
    return (fs::path(Glib::get_user_data_dir()) / "naomi" / "recent.json").string();
}

void Shell::note_recent(const std::string& path) {  // helper
    core::recents_add(m_recents, path);
    core::save_recents(recents_file(), m_recents);
    paint_recents();
}

void Shell::paint_recents() {  // helper: the submenu and the welcome page
    const auto names = core::recents_labels(m_recents);
    m_recents_menu->remove_all();
    for (std::size_t i = 0; i < m_recents.size(); ++i) {
        auto item = Gio::MenuItem::create(menu_label(names[i]), "");
        item->set_action_and_target("recents.open", Glib::Variant<Glib::ustring>::create(m_recents[i]));
        m_recents_menu->append_item(item);
    }
    auto tail = Gio::Menu::create();
    tail->append("Clear Recent", "recents.clear");
    m_recents_menu->append_section("", tail);
    m_recents_clear->set_enabled(!m_recents.empty());
    m_welcome.set_recents(m_recents, names);
}

// ── Settings and palettes ──────────────────────────────────────────────────

std::string Shell::settings_file() const {  // helper
    return (fs::path(Glib::get_user_config_dir()) / "naomi" / "settings.json").string();
}

std::string Shell::chosen_palette() const {  // helper
    return m_settings.get(core::choices::kPalette).value_or(core::shipped_palettes().front().id);
}

void Shell::load_settings() {  // helper
    std::string why;
    const bool ok = m_settings.load(settings_file(), why);
    m_palettes.start();
    m_palettes.wear(chosen_palette());
    paint_palettes();
    if (!ok) say("Settings: " + why);
}

void Shell::paint_palettes() {  // helper: the submenu
    m_palette_menu->remove_all();
    const auto section = [this](const std::vector<core::ShelfItem>& items) {
        auto part = Gio::Menu::create();
        for (const auto& p : items) {
            auto item = Gio::MenuItem::create(menu_label(p.title), "");
            item->set_action_and_target("win.palette", Glib::Variant<Glib::ustring>::create(p.id));
            part->append_item(item);
        }
        if (!items.empty()) m_palette_menu->append_section("", part);
    };
    section(core::shipped_palettes());
    section(m_palettes.mine());

    auto tail = Gio::Menu::create();
    tail->append(core::is_shipped(chosen_palette()) ? "Edit a Copy" : "Edit Palette", "win.edit-palette");
    if (m_choices.can_undo()) tail->append(menu_label("Undo " + m_choices.undo_label()), "win.undo-choice");
    if (m_choices.can_redo()) tail->append(menu_label("Redo " + m_choices.redo_label()), "win.redo-choice");
    m_palette_menu->append_section("", tail);

    m_act_palette->set_state(Glib::Variant<Glib::ustring>::create(chosen_palette()));
    m_act_undo_choice->set_enabled(m_choices.can_undo());
    m_act_redo_choice->set_enabled(m_choices.can_redo());
}

bool Shell::focus_is_text() {  // helper
    auto* w = get_focus();
    return w && (GTK_IS_TEXT_VIEW(w->gobj()) || GTK_IS_EDITABLE(w->gobj()));
}

}  // namespace naomi
