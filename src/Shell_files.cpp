#include "Shell.hpp"
#include "Log.hpp"

#include <giomm/asyncresult.h>
#include <giomm/file.h>
#include <gtkmm/alertdialog.h>

#include <filesystem>
#include <utility>

#include <unistd.h>

// Shell_files.cpp -- FILES. Opening, saving, and every question asked on the way.

namespace fs = std::filesystem;

namespace naomi {

namespace {
std::string quoted(const std::string& path) { return "“" + fs::path(path).filename().string() + "”"; }
}  // namespace

// ── Opening ────────────────────────────────────────────────────────────────

void Shell::open_target(const core::OpenTarget& t) {  // file
    std::error_code ec;
    if (fs::is_directory(t.path, ec)) { open_folder(t.path); return; }
    // With a line it is a place in a text; and so is the project that is open.
    if (t.line == 0 && core::is_project_file(t.path) && t.path != m_project_file && fs::is_regular_file(t.path, ec)) { open_project(t.path); return; }
    auto tab = tab_of(t.path);
    if (!tab) tab = open_document(t.path);
    if (!tab) return;
    show_tab(tab);
    end_comparison(tab);
    if (t.line > 0) tab->pane.go_to(t.line, t.column);
    tab->pane.focus_text();
}

TabPtr Shell::open_document(const std::string& path) {  // file
    // Read before there is a tab: a file that can't be opened leaves no trace.
    const TabPtr blank = m_tab && m_tab->blank() ? m_tab : nullptr;
    auto tab = std::make_shared<Tab>();
    std::string note, why;
    if (!read_into(*tab, path, note, why)) {
        show_error("Could not open " + quoted(path), why);
        return nullptr;
    }
    add_tab(tab);
    if (blank) drop_tab(blank);
    if (tab->stamp.exists) note_recent(path);
    if (!note.empty()) say(note);
    return tab;
}

bool Shell::read_into(Tab& tab, const std::string& path, std::string& note, std::string& why) {  // file
    core::TextFile file;
    std::error_code ec;
    const auto seen = core::glance(path);   // before the reading
    const bool fresh = !fs::exists(path, ec) && !ec && fs::is_directory(fs::path(path).parent_path(), ec);
    if (fresh) {
        note = "New file: it is made when you save";
    } else if (!core::read_text_file(path, file, why)) {
        if (auto lg = log::get(log::Area::Io)) lg->warn("open '{}': {}", path, why);
        return false;
    }

    const bool plain = core::longest_line(file.text) > core::kLongLine;
    if (plain) note = wraps() ? "Very long lines: colouring and wrapping are off for this file" : "Very long lines: colouring is off for this file";
    else if (!fresh && ::access(path.c_str(), W_OK) != 0) note = "This file is read-only: Save As keeps your changes elsewhere";
    else if (file.format.eol == core::Eol::Mixed) note = "This file mixes line endings: each line keeps its own";

    tab.doc = {true, path, false};
    tab.format = file.format;
    tab.stamp = file.stamp;
    tab.asleep = false;
    tab.gone = tab.parted = false;
    tab.seen = seen;
    if (fresh) tab.format = core::new_file_format(core::editor_rules(path));
    tab.pane.load(file.text, plain);
    m_built.try_emplace(path, file.text);   // the build may have spoken of its lines
    dress(tab);
    tab.watch.follow(path);
    if (auto lg = log::get(log::Area::Io))
        lg->info("opened '{}': {} bytes, {}, {}, {}", path, tab.stamp.size, tab.pane.language(),
                 core::encoding_name(tab.format.encoding), core::eol_name(tab.format.eol));
    return true;
}

// ── Saving ─────────────────────────────────────────────────────────────────

void Shell::write_to(const TabPtr& tab, const std::string& path, Then then, bool overwrite, const std::string& said) {  // file
    // Another name (Save As) has no earlier copy to compare with, and the file
    // dialog has already asked about replacing.
    const bool same = path == tab->doc.path;
    if (const auto other = same ? nullptr : tab_of(path); other && other != tab) {
        show_error(quoted(path) + " is open in another tab", "Close that tab first, or choose another name.");
        return;
    }
    std::string why;
    core::Stamp now;
    const core::Stamp was = tab->gone ? core::Stamp{} : tab->stamp;   // gone: it knows, and only a new one in its place is news
    const auto r = core::write_text_file(path, tab->pane.text(), tab->format, same && !overwrite ? &was : nullptr, now, why);
    if (auto lg = log::get(log::Area::Io))
        lg->info("save '{}': {}", path, r == core::Save::Ok ? "ok" : why);

    switch (r) {
        case core::Save::Ok:
            if (!same) language_follows(*tab, path);
            tab->doc.path = path;
            tab->stamp = now;
            tab->seen = core::glance(path);
            tab->gone = false;
            tab->notice.hush();
            tab->watch.follow(path);
            if (!same) dress(*tab);
            if (fs::path(path).filename() == ".editorconfig") check_rules();
            mark_saved(tab);
            let_go(tab);
            note_recent(path);
            paint_tabs();
            if (!same && tab == m_tab) { follow_preview(); follow_git(); }
            if (!same) follow_help();
            m_git.soon();
            m_help.look_again();
            session_changed();
            say(said);
            project_saved(path);
            then();
            return;
        case core::Save::ChangedOnDisk: {
            std::error_code ec;
            const bool gone = !fs::exists(path, ec);
            ask(quoted(path) + (gone ? " is gone from the disk" : " changed on disk"),
                gone ? "It was deleted or moved after you opened it. Saving puts it back."
                     : tab->stamp.exists ? "Something else wrote to it after you opened it. Overwriting loses those changes."
                                      : "It appeared after you started. Overwriting loses what is in it.",
                {"Cancel", "Save As…", gone ? "Save" : "Overwrite"}, [this, tab, path, then](int answer) {
                    if (answer == 1) save_as_then(tab, then);
                    if (answer == 2) write_to(tab, path, then, true);
                });
            return;
        }
        case core::Save::CannotEncode:
            ask("Save " + quoted(path) + " as UTF-8?", why + " UTF-8 can hold every character.",
                {"Cancel", "Save as UTF-8"}, [this, tab, path, then, overwrite](int answer) {
                    if (answer != 1) return;
                    tab->format.encoding = core::Encoding::Utf8;
                    tab->format.bom = false;
                    write_to(tab, path, then, overwrite);
                });
            return;
        case core::Save::Failed:
            show_error("Could not save " + quoted(path), why + " Your text is still here.");
            return;
    }
}

void Shell::save_as_then(const TabPtr& tab, Then then) {  // file
    auto dialog = Gtk::FileDialog::create();
    dialog->set_title("Save as");
    dialog->set_modal(true);
    if (tab->doc.path.empty()) {
        dialog->set_initial_name("Untitled.txt");
        if (!m_tree.root().empty()) dialog->set_initial_folder(Gio::File::create_for_path(m_tree.root()));
    } else {
        const fs::path p(tab->doc.path);
        dialog->set_initial_folder(Gio::File::create_for_path(p.parent_path().string()));
        dialog->set_initial_name(p.filename().string());
    }
    ++m_dialogs;
    dialog->save(*this, [this, tab, dialog, then](const Glib::RefPtr<Gio::AsyncResult>& result) {
        std::string path;
        try {
            if (auto file = dialog->save_finish(result)) path = file->get_path();
        } catch (const Glib::Error&) {}   // dismissed
        --m_dialogs;
        if (!path.empty()) save_to(tab, core::tidy_path(path), then);
        dialog_done();
    });
}

void Shell::ask_unsaved_then(Then then) {  // file
    const auto dirty = unsaved();
    if (dirty.empty()) { then(); return; }
    if (dirty.size() == 1) {
        show_tab(dirty.front());
        confirm_close(dirty.front(), then);
        return;
    }
    std::string names;
    for (std::size_t i = 0; i < dirty.size() && i < 8; ++i) names += core::doc_display_name(dirty[i]->doc) + "\n";
    if (dirty.size() > 8) names += "and " + std::to_string(dirty.size() - 8) + " more\n";
    ask("Save changes to " + std::to_string(dirty.size()) + " files?",
        names + "\nYour changes will be lost if you don't save them.", {"Cancel", "Don't Save", "Save All"},
        [this, then, front = m_tab](int answer) {
            if (answer == 1) then();
            // Saving goes through the tabs; next time starts on the one you left.
            if (answer == 2) save_all_then([this, then, front] { show_tab(front); then(); });
        });
}

void Shell::save_all_then(Then then) {  // file
    const auto dirty = unsaved();
    if (dirty.empty()) { then(); return; }
    const auto tab = dirty.front();
    show_tab(tab);   // a question about it should have it in view
    const auto next = [this, then] { save_all_then(then); };
    if (tab->doc.path.empty()) save_as_then(tab, next);
    else save_to(tab, tab->doc.path, next);
}

// ── Asking ─────────────────────────────────────────────────────────────────

// `then` runs once it is safe: nothing unsaved, or saved, or told not to.
void Shell::confirm_close(const TabPtr& tab, Then then) {  // file
    if (!tab->doc.dirty) { then(); return; }
    ask("Save changes to “" + core::doc_display_name(tab->doc) + "”?",
        "Your changes will be lost if you don't save them.",
        {"Cancel", "Don't Save", "Save"}, [this, tab, then](int answer) {
            if (answer == 1) then();
            if (answer != 2) return;
            if (tab->doc.path.empty()) save_as_then(tab, then);
            else save_to(tab, tab->doc.path, then);
        });
}

void Shell::ask(const std::string& heading, const std::string& detail,
                const std::vector<Glib::ustring>& buttons, std::function<void(int)> answer) {  // file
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

void Shell::show_error(const std::string& heading, const std::string& detail) {  // file
    ask(heading, detail, {"OK"}, [](int) {});
}

void Shell::dialog_done() {  // file: open what arrived meanwhile
    while (m_dialogs == 0 && !m_waiting.empty() && !m_quitting) {
        const auto t = m_waiting.front();
        m_waiting.erase(m_waiting.begin());
        open_target(t);
    }
    if (m_check_later) check_disks();
}

}  // namespace naomi
