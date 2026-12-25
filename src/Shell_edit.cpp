#include "Shell.hpp"
#include "Log.hpp"
#include "Look.hpp"
#include "core/Diff.hpp"

#include <glibmm/main.h>
#include <glibmm/miscutils.h>

#include <algorithm>
#include <filesystem>
#include <utility>

// Shell_edit.cpp -- EDITING. The keys that work on lines, going to one, the
// language chosen by hand, what the project's .editorconfig asks, and zoom. What
// a key makes of the text is core/LineEdits; what a project asks, core/EditorConfig.

namespace fs = std::filesystem;

namespace naomi {

namespace {
// What core/Languages knows a tab by: its file, or, without one, a name of its own.
std::string known_as(const Tab& tab) { return tab.doc.path.empty() ? "#" + std::to_string(tab.number) : tab.doc.path; }
}  // namespace

// ── Lines ──────────────────────────────────────────────────────────────────

bool Shell::in_the_text() {  // edit: a key for the text, pressed in a box or the tree, isn't meant for it
    auto* w = get_focus();
    if (m_tab && m_tab->comparing) { say("This is only to look at: Esc goes back to the text"); return false; }
    if (m_tab && !(w && (GTK_IS_EDITABLE(w->gobj()) || w->is_ancestor(m_tree) || w->is_ancestor(m_below)))) return true;
    if (m_tab) say("That key works on the text: click in it first");
    return false;
}

void Shell::on_comment() {  // edit: Ctrl+/
    if (!in_the_text()) return;
    auto& pane = m_tab->pane;
    const auto marks = pane.comment_marks();
    if (marks == core::CommentMarks{}) { say("Naomi knows no way to write a comment in " + pane.language()); return; }
    const auto e = core::toggle_comment(pane.text(), pane.caret(), marks);
    if (!e.why.empty()) say(e.why);
    pane.edit(e);
}

void Shell::on_duplicate(bool down) {  // edit: Shift+Alt+Down, Shift+Alt+Up
    if (in_the_text()) m_tab->pane.edit(core::duplicate_lines(m_tab->pane.text(), m_tab->pane.caret(), down));
}

// ── Going to a line ────────────────────────────────────────────────────────

void Shell::on_go_to_line() {  // edit: Ctrl+G
    if (!m_tab) return;
    end_comparison(m_tab);
    if (m_find.get_visible()) close_find();   // one bar at a time
    if (m_rename.get_visible()) close_rename();
    m_go.open(m_tab->pane.line(), m_tab->pane.lines());
}

void Shell::close_go() {  // edit
    m_go.set_visible(false);
    focus_text();
}

// ── The language ───────────────────────────────────────────────────────────

void Shell::dress(Tab& tab) {  // edit: once its text is there, and whenever its name changes
    tab.pane.set_rules(core::editor_rules(tab.doc.path), core::usual_indent(m_settings.get(core::choices::kIndent)));
    tab.pane.set_language_for(tab.doc.path, m_languages.of(known_as(tab)).value_or(""));
    paint_stops(tab);
}

void Shell::check_rules() {  // edit: an .editorconfig may have been written, or the settings say otherwise
    const auto usual = core::usual_indent(m_settings.get(core::choices::kIndent));
    for (const auto& t : m_tabs) if (!t->asleep) t->pane.set_rules(core::editor_rules(t->doc.path), usual);
    if (m_tab) update_status();
    info_soon();
}

std::string Shell::language_as(const Tab& tab, const std::string& path) const {  // edit
    const auto plain = [](const std::string& id) { return id == core::Languages::kPlain ? "" : id; };
    if (const auto own = path.empty() ? std::nullopt : m_languages.of(path)) return plain(*own);
    const std::string by_name = tab.pane.language_by_name(path);
    return by_name.empty() ? plain(tab.pane.chosen_language()) : by_name;   // a name that doesn't say changes nothing
}

void Shell::language_follows(const Tab& tab, const std::string& path) {  // edit: it is about to be called that
    m_languages.saved_as(known_as(tab), path, tab.pane.language_by_name(path).empty());
    save_languages();
}

void Shell::on_language() {  // edit: Ctrl+Shift+L, or a click on it in the status line
    if (!m_tab) return;
    m_quick.stop();
    std::string by_name = "Plain text";
    const std::string id = m_tab->pane.language_by_name(m_tab->doc.path);
    for (const auto& [name, one] : EditorPane::languages()) if (one == id) by_name = name;
    m_language_box.start(EditorPane::languages(), by_name, m_tab->pane.chosen_language());
}

void Shell::on_language_chosen(const std::optional<std::string>& id, const std::string& title) {  // edit
    if (m_tab) core::choices::language(m_choices, m_desk, known_as(*m_tab), id, title);
}

void Shell::language_changed(const std::string& file) {  // edit: chosen, undone or redone
    for (const auto& t : m_tabs) if (!t->asleep && known_as(*t) == file) dress(*t);
    follow_help();
    update_status();
    info_soon();
    save_languages();
}

std::string Shell::languages_file() const {  // edit
    return (fs::path(Glib::get_user_data_dir()) / "naomi" / "languages.json").string();
}

void Shell::save_languages() {  // edit
    std::string why;
    if (!m_languages.save(languages_file(), why)) say("The languages you chose could not be saved: " + why);
}

// ── Saving as the project asks ─────────────────────────────────────────────

// Before a save is written. In the text, not behind its back: what you see is
// what is on the disk, and Ctrl+Z takes it back.
void Shell::tidy_for(const TabPtr& tab, const std::string& path) {  // edit
    const auto rules = core::editor_rules(path);
    const std::string text = tab->pane.text(), language = language_as(*tab, path);
    const std::string now = core::as_rules_say(text, rules, language == "markdown", !core::formatter_for(language, path));
    if (now != text) tab->pane.reshape(core::edits_between(text, now));
}

// ── Wrapping ───────────────────────────────────────────────────────────────

bool Shell::wraps() const { return m_settings.get(core::choices::kWrap) != "no"; }  // edit

void Shell::on_wrap() {  // edit: Alt+Z, or the menu
    core::choices::wrap(m_choices, m_desk, !wraps());
    // Where nothing is to be seen of it, why.
    if (m_tab && m_tab->comparing) say("In a comparison lines are never wrapped: its rows stand side by side");
    else if (m_tab && m_tab->pane.plain() && wraps()) say("Not in this file: its lines are too long to wrap");
}

void Shell::wear_wrap() {  // edit
    m_act_wrap->change_state(wraps());
    for (const auto& t : m_tabs) t->pane.wrap(wraps());
}

// ── Zoom ───────────────────────────────────────────────────────────────────

void Shell::on_zoom(int by) {  // edit: 0 is back to its own size
    const int to = by == 0 ? 100 : std::clamp((m_window.zoom / 10 + by) * 10, core::kLeastZoom, core::kMostZoom);
    if (to != m_window.zoom) {
        m_window.zoom = to;
        if (m_tab && m_tab->compare) m_tab->compare->resize([this] { wear_font(); });
        else if (m_tab) m_tab->pane.resize([this] { wear_font(); });
        else wear_font();
        session_changed();
    }
    m_said.clear();
    update_status();   // it says how much
}

void Shell::wear_font() {  // edit: the one chosen, at the size it is zoomed to
    look::font(m_settings.get(core::choices::kFont).value_or(""), m_window.zoom);
    m_debug_pane.program.font(m_settings.get(core::choices::kFont).value_or(""), m_window.zoom);
    m_terminal.font(m_settings.get(core::choices::kFont).value_or(""), m_window.zoom);
}

}  // namespace naomi
