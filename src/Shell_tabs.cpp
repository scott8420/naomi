#include "Shell.hpp"
#include "Log.hpp"
#include "core/Recents.hpp"

#include <giomm/simpleaction.h>
#include <glibmm/main.h>

#include <algorithm>
#include <filesystem>
#include <utility>

// Shell_tabs.cpp -- TABS. The strip, and the session that brings it back.

namespace fs = std::filesystem;

namespace naomi {

namespace {
constexpr std::size_t kMaxClosed = 30;
}

TabPtr Shell::add_tab(TabPtr tab) {  // tab: after the current one
    if (!tab) tab = std::make_shared<Tab>();
    bind_tab(tab);
    const auto here = std::find(m_tabs.begin(), m_tabs.end(), m_tab);
    const auto at = here == m_tabs.end() ? m_tabs.size() : static_cast<std::size_t>(here - m_tabs.begin()) + 1;
    m_tabs.insert(m_tabs.begin() + static_cast<std::ptrdiff_t>(at), tab);   // before the strip: it may switch at once
    m_strip.insert_page(tab->page, tab->head, static_cast<int>(at));
    m_strip.set_tab_reorderable(tab->page);
    tab->pane.set_menu(build_names_menu());
    paint_tabs();
    session_changed();
    return tab;
}

void Shell::drop_tab(const TabPtr& given) {  // tab: gone, no questions
    const TabPtr tab = given;   // it may be m_tab itself
    const auto it = std::find(m_tabs.begin(), m_tabs.end(), tab);
    if (it == m_tabs.end()) return;
    if (!tab->doc.path.empty()) {
        std::erase_if(m_closed, [&](const auto& c) { return c.path == tab->doc.path; });
        m_closed.push_back({tab->doc.path, tab->line(), tab->column(), tab->reading});
        if (m_closed.size() > kMaxClosed) m_closed.erase(m_closed.begin());
        m_act_reopen->set_enabled(true);
    }
    if (tab->doc.dirty && !tab->asleep) settle_on_disk(m_plan, *tab);
    tab->format_run.stop();
    tab->watch.follow("");
    let_go(tab);
    const auto page = static_cast<int>(it - m_tabs.begin());
    m_tabs.erase(it);
    if (m_tab == tab) m_tab = nullptr;
    m_strip.remove_page(page);   // the strip moves on to a neighbour: on_shown
    if (m_tabs.empty()) on_shown(0);
    else follow_help();
    paint_tabs();
    session_changed();
}

void Shell::on_close_tab(const TabPtr& given) {  // tab: asks first
    const TabPtr tab = given;
    if (m_dialogs > 0) return;
    if (tab->doc.dirty) show_tab(tab);
    confirm_close(tab, [this, tab] {
        drop_tab(tab);
        focus_text();
    });
}

void Shell::on_reopen() {  // tab: the last one closed
    std::string gone;
    while (!m_closed.empty()) {
        const auto c = m_closed.back();
        m_closed.pop_back();
        std::error_code ec;
        if (tab_of(c.path)) continue;
        if (!fs::exists(c.path, ec)) { gone = c.path; continue; }
        open_target({c.path, c.line, c.column});
        if (c.reading && m_tab && m_tab->doc.path == c.path) {
            m_tab->reading = true;
            follow_preview();
        }
        break;
    }
    m_act_reopen->set_enabled(!m_closed.empty());
    if (!gone.empty()) say("“" + fs::path(gone).filename().string() + "” is not there any more");
}

void Shell::on_step_tab(int by) {  // tab: round and round
    const auto n = static_cast<int>(m_tabs.size());
    if (n < 2) return;
    m_strip.set_current_page((m_strip.get_current_page() + by + n) % n);
    focus_text();
}

void Shell::show_tab(const TabPtr& tab) {  // tab
    const auto it = std::find(m_tabs.begin(), m_tabs.end(), tab);
    if (it == m_tabs.end()) return;
    m_strip.set_current_page(static_cast<int>(it - m_tabs.begin()));
    if (m_tab != tab) on_shown(static_cast<guint>(it - m_tabs.begin()));   // it was in front already
    tab->focus_text();
}

void Shell::on_shown(guint page) {  // tab: the strip switched
    if (m_restoring) return;
    if (m_tab) m_tab->pane.mark("", false);
    m_tab = page < m_tabs.size() ? m_tabs[page] : nullptr;
    m_go.set_visible(false);   // "of 529" was the other one's
    if (m_rename.get_visible()) close_rename();
    m_renaming = {};
    if (m_tab && m_tab->comparing) m_find.shut();   // it searches the text, which isn't there
    m_language_box.stop();
    m_say_timer.disconnect();
    m_said.clear();
    if (m_tab && m_tab->asleep) wake(m_tab);
    mark_tab(false);
    follow_preview();
    follow_git();
    mark_lines();
    follow_help();
    if (m_tab) m_tree.select(m_tab->doc.path);
    m_info_of.clear();
    info_soon();
    update_title();
    update_status();
    update_undo();
    session_changed();
    // A click on the strip leaves the keyboard nowhere useful.
    Glib::signal_idle().connect_once([this, tab = m_tab] {
        if (tab && tab == m_tab && !m_quick.get_visible() && !m_language_box.get_visible()) {
            auto* w = get_focus();
            if (!w || !w->get_mapped() || w->is_ancestor(m_strip)) tab->focus_text();
        }
    });
}

void Shell::wake(const TabPtr& tab) {  // tab: read a sleeping one
    const int line = tab->asleep_line, column = tab->asleep_column;
    const std::string path = tab->doc.path;
    std::string note, why;
    std::error_code ec;
    if (fs::exists(path, ec) && read_into(*tab, path, note, why)) {
        tab->pane.go_to(line, column);
        if (!note.empty()) say(note);
        return;
    }
    // Not from here: the strip is in the middle of switching to it.
    Glib::signal_idle().connect_once([this, tab, why] {
        drop_tab(tab);
        say("“" + core::doc_display_name(tab->doc) + "” could not be opened. " + (why.empty() ? "It is not there any more." : why));
    });
}

TabPtr Shell::tab_of(const std::string& path) const {  // tab
    const auto it = std::find_if(m_tabs.begin(), m_tabs.end(), [&](const TabPtr& t) { return t->doc.path == path; });
    return it == m_tabs.end() || path.empty() ? nullptr : *it;
}

TabPtr Shell::tab_of(Gtk::Widget* page) const {  // tab
    const auto it = std::find_if(m_tabs.begin(), m_tabs.end(), [&](const TabPtr& t) { return &t->page == page; });
    return it == m_tabs.end() ? nullptr : *it;
}

std::vector<TabPtr> Shell::unsaved() const {  // tab
    std::vector<TabPtr> out;
    for (const auto& t : m_tabs) if (t->doc.dirty) out.push_back(t);
    return out;
}

void Shell::paint_tabs() {  // tab
    std::vector<std::string> paths;   // two of the same name get their folder's, as in the recents
    for (const auto& t : m_tabs) paths.push_back(t->doc.path);
    const auto names = core::recents_labels(paths);
    for (std::size_t i = 0; i < m_tabs.size(); ++i)
        m_tabs[i]->paint(paths[i].empty() ? core::doc_display_name(m_tabs[i]->doc) : names[i]);

    const bool none = m_tabs.empty();
    m_stack.set_visible_child(none ? "welcome" : "tabs");
    m_save_button.set_visible(!none);
    for (const auto& name : core::doc_actions())
        if (auto a = std::dynamic_pointer_cast<Gio::SimpleAction>(lookup_action(name))) a->set_enabled(!none);
    update_title();
    update_status();
}

void Shell::focus_text() {  // tab: or the welcome page
    if (m_tab) m_tab->focus_text();
    else m_welcome.focus_first();
}

// ── The session ────────────────────────────────────────────────────────────

int Shell::put_tabs(const std::vector<core::Session::Tab>& tabs, int active, std::vector<std::string>& gone) {  // tab
    std::error_code ec;
    int front = -1;
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        const auto& t = tabs[i];
        if (!fs::exists(t.path, ec)) { gone.push_back(t.path); continue; }
        if (tab_of(t.path)) continue;
        if (static_cast<int>(i) <= active) front = static_cast<int>(m_tabs.size());   // it, or the last before it
        auto tab = std::make_shared<Tab>();
        tab->doc.path = t.path;
        tab->asleep = true;
        tab->asleep_line = t.line;
        tab->asleep_column = t.column;
        tab->reading = t.reading;
        add_tab(tab);
    }
    paint_tabs();
    return front;
}

std::vector<core::Session::Tab> Shell::tabs_now(int& active) const {  // tab
    std::vector<core::Session::Tab> out;
    active = -1;
    for (const auto& t : m_tabs) {
        if (t->doc.path.empty()) continue;
        if (t == m_tab) active = static_cast<int>(out.size());
        out.push_back({t->doc.path, t->line(), t->column(), t->reading});
    }
    return out;
}

void Shell::load_session(std::string trouble) {  // tab
    auto s = core::load_session(session_file());
    m_restoring = true;
    m_window = s;
    std::error_code ec;
    if (!s.project.empty()) {
        core::ProjectFile p;
        std::string why;
        if (core::load_project_file(s.project, p, why)) {
            m_project_file = s.project;
            m_settings.open_own(p.settings);
            const auto folder = fs::canonical(p.folder, ec);
            if (!ec && folder.string() != s.folder) {   // it was written there since: what the file says, then
                s.folder = folder.string();
                s.expanded = p.expanded;
                s.tabs = p.tabs;
                s.active = p.active;
            }
        } else trouble = "The project “" + core::project_title(s.project) + "” could not be opened, so your own settings are in use. " + why;
    }
    wear_settings();   // before the tabs: they are born wearing the palette
    set_default_size(s.width, s.height);
    if (s.maximized) maximize();
    m_paned.set_position(s.tree_width);

    std::vector<std::string> gone;
    if (!s.folder.empty()) {
        if (fs::is_directory(s.folder, ec)) m_tree.open(s.folder, s.expanded);
        else gone.push_back(s.folder);
    }
    const int active = put_tabs(s.tabs, s.active, gone);
    m_tree_blank = s.tree_blank;
    show_tree(s.tree_shown);
    m_preview_on = s.preview_shown;
    m_restoring = false;
    paint_project();
    if (s.info_shown) show_info(true);

    if (!m_tabs.empty()) show_tab(m_tabs[static_cast<std::size_t>(std::max(active, 0))]);
    else { on_shown(0); focus_text(); }
    if (!trouble.empty()) say(trouble);
    else if (!gone.empty())
        say("Not there any more: “" + fs::path(gone.front()).filename().string() + "”" +
            (gone.size() > 1 ? " and " + std::to_string(gone.size() - 1) + " more" : ""));
}

void Shell::session_changed() {  // tab: in a moment
    if (m_restoring) return;
    m_session_timer.disconnect();
    m_session_timer = Glib::signal_timeout().connect([this] { save_session(); return false; }, 1000);
}

void Shell::save_session() {  // tab: now
    m_session_timer.disconnect();
    save_plan();
    core::Session s = m_window;
    s.tabs = tabs_now(s.active);
    s.project = m_project_file;
    s.tree_blank = m_tree_blank;
    s.folder = m_tree.root();
    s.expanded = m_tree.expanded();
    m_act_tree->get_state(s.tree_shown);
    s.preview_shown = m_preview_on;
    s.info_shown = m_info.out();
    if (m_preview.get_visible() && m_share_set && m_pair.get_width() > 0) s.preview_share = m_pair.get_position() * 100 / m_pair.get_width();
    s.maximized = is_maximized();
    if (m_tree.get_visible()) s.tree_width = m_paned.get_position();
    if (!s.maximized && get_width() > 0) {
        // The default size follows the window as it is dragged.
        get_default_size(s.width, s.height);
    }
    m_window = s;
    std::string why;
    if (!core::save_session(session_file(), s, why))
        if (auto lg = log::get(log::Area::Io)) lg->warn("session not saved: {}", why);
}

}  // namespace naomi
