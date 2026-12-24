#include "GoBar.hpp"
#include "core/LineEdits.hpp"

namespace naomi {

GoBar::GoBar(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::HORIZONTAL, 10),
      m_label("shell.go.label", "Go to line"),
      m_note("shell.go.note"),
      m_entry("shell.go.entry"),
      m_shut("shell.go.shut") {
    add_css_class("find-bar");
    set_visible(false);
    m_entry.set_placeholder_text("Line, or line:column");
    m_entry.set_max_width_chars(20);
    m_label.set_mnemonic_widget(m_entry);
    m_note.set_hexpand(true);
    m_note.set_xalign(0.0f);
    m_note.add_css_class("dim");
    m_note.add_css_class("numeric");
    m_shut.set_icon_name("window-close-symbolic");
    m_shut.set_tooltip_text("Close (Esc)");
    m_shut.set_has_frame(false);
    m_shut.set_focus_on_click(false);
    m_shut.set_valign(Gtk::Align::CENTER);
    m_shut.add_css_class("tool");
    append(m_label);
    append(m_entry);
    append(m_note);
    append(m_shut);

    m_entry.signal_changed().connect([this] {
        if (m_entry.get_text().empty() || core::parse_place(m_entry.get_text())) m_entry.remove_css_class("nothing");
        else m_entry.add_css_class("nothing");
    });
    m_entry.signal_activate().connect([this] {
        const auto to = core::parse_place(m_entry.get_text());
        if (to && on_go) on_go(to->first, to->second);
    });
    m_shut.signal_clicked().connect([this] { if (on_closed) on_closed(); });
}

void GoBar::open(int line, int lines) {
    set_visible(true);
    m_entry.set_text(std::to_string(line));
    m_note.set_text("of " + std::to_string(lines));
    m_entry.grab_focus();   // selects it: typing starts afresh
}

}  // namespace naomi
