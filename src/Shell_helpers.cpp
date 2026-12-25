#include "Shell.hpp"
#include "SettingsWindow.hpp"
#include "core/Recents.hpp"

#include <giomm/menuitem.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>
#include <glibmm/variant.h>

#include <filesystem>

// Shell_helpers.cpp -- HELPERS. Painting: the title, the status line, the
// recents, the palettes, and what can be undone.

namespace fs = std::filesystem;

namespace naomi {

namespace {
// Menu labels read _ as "underline the next letter".
std::string menu_label(const std::string& s) {
    std::string out;
    for (const char c : s) out += c == '_' ? std::string("__") : std::string(1, c);
    return out;
}
}  // namespace

std::string Shell::with_tilde(const std::string& path) {  // helper
    const std::string home = Glib::get_home_dir();
    return !home.empty() && path.starts_with(home + "/") ? "~" + path.substr(home.size()) : path;
}

// ── Painting ───────────────────────────────────────────────────────────────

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
    const std::string app = m_project_file.empty() ? "Naomi" : core::project_title(m_project_file) + " — Naomi";
    set_title(core::window_title(app, m_tab ? m_tab->doc : core::DocState{}));
}

void Shell::update_status() {  // helper
    // The welcome page has no status line unless there is something to say.
    const std::string& message = !m_said.empty() ? m_said : m_trouble;
    m_status.set_visible(m_tab || !message.empty());
    for (Gtk::Widget* w : std::initializer_list<Gtk::Widget*>{&m_status_place, &m_status_language, &m_status_right}) w->set_visible(static_cast<bool>(m_tab));
    paint_help();
    if (m_tab && m_tab->comparing) m_status_place.set_visible(false);   // the caret is in the text behind it
    m_status_left.set_text(!message.empty() ? message : !m_tab || m_tab->doc.path.empty() ? "Not saved yet" : with_tilde(m_tab->doc.path));
    m_status_left.set_ellipsize(message.empty() ? Pango::EllipsizeMode::MIDDLE : Pango::EllipsizeMode::END);
    m_status_left.set_tooltip_text(message);
    if (message.empty() || message != m_trouble) m_status_left.remove_css_class("trouble");
    else m_status_left.add_css_class("trouble");
    const auto* git = m_tab ? m_git.of(m_tab->doc.path) : nullptr;
    m_status_branch.set_visible(git && !git->branch_name().empty());
    if (!m_tab) return;
    if (git) {
        m_status_branch.set_text(git->branch_name());
        std::string more = "Branch " + git->branch_name() + "\n" + git->summary();
        if (git->ahead || git->behind) more += "\n" + std::to_string(git->ahead) + " to push, " + std::to_string(git->behind) + " to pull, as last fetched";
        m_status_branch.set_tooltip_text(more);
    }
    const auto& f = m_tab->format;
    m_status_place.set_text("Line " + std::to_string(m_tab->line()) + ", Col " + std::to_string(m_tab->column()));
    m_status_language.set_label(m_tab->pane.language());
    m_status_right.set_text(core::indent_name(m_tab->pane.indent()) + "   ·   " + core::encoding_name(f.encoding) +
                            (f.bom ? " BOM" : "") + "   ·   " + core::eol_name(f.eol) +
                            (m_window.zoom == 100 ? "" : "   ·   " + std::to_string(m_window.zoom) + "%"));
}

void Shell::update_undo() {  // helper
    m_act_undo->set_enabled(m_tab && m_tab->pane.can_undo());
    m_act_redo->set_enabled(m_tab && m_tab->pane.can_redo());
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
    auto names = core::recents_labels(m_recents);
    std::error_code ec;
    for (std::size_t i = 0; i < names.size(); ++i) if (fs::is_directory(m_recents[i], ec)) names[i] += "/";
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

std::string Shell::session_file() const {  // helper
    return (fs::path(Glib::get_user_data_dir()) / "naomi" / "session.json").string();
}

std::string Shell::chosen_palette() const {  // helper
    return m_settings.get(core::choices::kPalette).value_or(core::shipped_palettes().front().id);
}

std::string Shell::load_settings() {  // helper
    std::string why;
    m_palettes.start();
    return m_settings.load(settings_file(), why) ? "" : "Settings: " + why;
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
    std::vector<core::ShelfItem> dark, light;
    for (const auto& p : core::shipped_palettes()) (p.light ? light : dark).push_back(p);
    section(dark);
    section(light);
    section(m_palettes.mine());

    auto tail = Gio::Menu::create();
    tail->append(core::is_shipped(chosen_palette()) ? "Edit a Copy" : "Edit Palette", "win.edit-palette");
    m_palette_menu->append_section("", tail);

    m_act_palette->set_state(Glib::Variant<Glib::ustring>::create(chosen_palette()));
}

void Shell::paint_settings() {  // helper
    if (!m_settings_window) return;
    SettingsWindow::State s;
    s.palettes = core::shipped_palettes();
    for (const auto& p : m_palettes.mine()) s.palettes.push_back(p);
    s.palette = chosen_palette();
    s.font = m_settings.get(core::choices::kFont);
    s.show_all = show_all();
    s.wrap = wraps();
    s.check_typing = checks_typing();
    s.offer_typing = offers_typing();
    s.indent = m_settings.get(core::choices::kIndent);
    s.project = m_project_file.empty() ? "" : core::project_title(m_project_file);
    s.file = with_tilde(m_project_file.empty() ? settings_file() : m_project_file);
    s.build = m_settings.get(core::choices::kBuild).value_or("");
    for (const auto& f : core::formatters()) s.on_save.push_back(core::on_save_switch(f, m_settings.get(core::on_save_key(f))));
    m_settings_window->paint(s);
}

void Shell::paint_choices() {  // helper: "Undo Rename ..." in the menu
    m_choice_menu->remove_all();
    if (m_choices.can_undo()) m_choice_menu->append(menu_label("Undo " + m_choices.undo_label()), "win.undo-choice");
    if (m_choices.can_redo()) m_choice_menu->append(menu_label("Redo " + m_choices.redo_label()), "win.redo-choice");
    m_act_undo_choice->set_enabled(m_choices.can_undo());
    m_act_redo_choice->set_enabled(m_choices.can_redo());
}

bool Shell::focus_is_text() {  // helper
    auto* w = get_focus();
    return w && (GTK_IS_TEXT_VIEW(w->gobj()) || GTK_IS_EDITABLE(w->gobj()));
}

}  // namespace naomi
