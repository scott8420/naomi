#include "Shell.hpp"
#include "core/OpenTarget.hpp"

#include <giomm/asyncresult.h>
#include <gtkmm/error.h>
#include <gtkmm/urilauncher.h>

#include <algorithm>
#include <filesystem>

// Shell_preview.cpp -- THE PREVIEW. One pane beside the text; it shows the tab
// in front, if that is a kind of file that has one (core/Preview).

namespace fs = std::filesystem;

namespace naomi {

bool Shell::preview_wanted() const {  // preview
    return m_preview_on || (m_tab && m_tab->reading);
}

void Shell::on_preview() {  // preview: Ctrl+Shift+V
    if (!m_tab) return;
    if (core::preview_kind(m_tab->doc.path) == core::PreviewKind::None) {
        say(m_tab->doc.path.empty() ? "Save it as .md, .html or .svg first: the name says how to show it"
                                    : "No preview for this file: Markdown, HTML and SVG have one");
        return;
    }
    const bool back = m_tab->comparing;   // it was hidden for that
    end_comparison(m_tab);
    m_preview_on = back || !preview_wanted();
    m_tab->reading = false;
    follow_preview();
    session_changed();
}

// The tab in front changed, or its name did, or what is wanted.
void Shell::follow_preview() {  // preview
    const auto kind = m_tab ? core::preview_kind(m_tab->doc.path) : core::PreviewKind::None;
    const bool any = kind != core::PreviewKind::None, shown = any && preview_wanted() && !m_tab->comparing;
    m_preview_button.set_visible(any);
    m_act_preview->change_state(any ? shown : m_preview_on);
    m_act_preview_web->set_enabled(shown);
    m_act_preview_web->change_state(shown && m_tab->preview_web);
    if (shown) {
        m_preview.show(kind, m_tab->doc.path, m_tab->preview_web);
        m_preview.scroll_to(m_tab->pane.place());
        return;
    }
    const bool had = get_focus() && get_focus()->is_ancestor(m_preview);
    const bool later = m_preview_on || std::any_of(m_tabs.begin(), m_tabs.end(), [](const TabPtr& t) { return t->reading; });
    if (later) m_preview.set_visible(false);   // only until the next such tab
    else m_preview.shut();
    if (had) focus_text();
}

void Shell::on_preview_web() {  // preview: scripts and the web, for this file, until it is closed
    if (!m_tab) return;
    m_tab->preview_web = !m_tab->preview_web;
    follow_preview();
}

void Shell::on_preview_link(const std::string& uri) {  // preview
    if (!m_tab) return;
    const auto link = core::resolve_link(uri, m_tab->doc.path);
    switch (link.kind) {
        case core::Link::Kind::Here:
            m_preview.go_to_heading(link.anchor);
            return;
        case core::Link::Kind::Web: {
            auto launcher = Gtk::UriLauncher::create(link.uri);
            launcher->launch(*this, [this, launcher, uri](const Glib::RefPtr<Gio::AsyncResult>& result) {
                try { launcher->launch_finish(result); }
                catch (const Gtk::DialogError& e) {
                    if (e.code() != Gtk::DialogError::DISMISSED) say("Could not open " + uri);
                } catch (const Glib::Error& e) { say("Could not open " + uri + ": " + e.what()); }
            });
            return;
        }
        case core::Link::Kind::File: {
            std::error_code ec;
            if (!fs::exists(link.path, ec)) { say("The link leads to " + link.path + ", which is not there"); return; }
            open_target({core::tidy_path(link.path), link.line, link.line ? 1 : 0});
            if (link.line == 0 && !link.anchor.empty() && m_tab && m_preview.get_visible() &&
                m_tab->doc.path == core::tidy_path(link.path)) m_preview.go_to_heading(link.anchor);
            return;
        }
        case core::Link::Kind::Nothing:
            say("Naomi doesn't follow links like " + link.uri.substr(0, 80));
            return;
    }
}

}  // namespace naomi
