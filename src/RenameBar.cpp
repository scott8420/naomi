#include "RenameBar.hpp"

namespace naomi {

RenameBar::RenameBar(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::HORIZONTAL, 10),
      m_label("shell.rename.label"),
      m_note("shell.rename.note"),
      m_entry("shell.rename.entry"),
      m_go("shell.rename.go", "Rename"),
      m_shut("shell.rename.shut") {
    add_css_class("find-bar");
    set_visible(false);
    m_entry.set_width_chars(28);
    m_label.set_mnemonic_widget(m_entry);
    m_note.set_hexpand(true);
    m_note.set_xalign(0.0f);
    m_note.set_ellipsize(Pango::EllipsizeMode::END);
    m_go.add_css_class("ghost");
    m_go.add_css_class("small");
    m_go.set_valign(Gtk::Align::CENTER);
    m_go.set_tooltip_text("Everywhere in the project (Enter)");
    m_shut.set_icon_name("window-close-symbolic");
    m_shut.set_tooltip_text("Close (Esc)");
    m_shut.set_has_frame(false);
    m_shut.set_valign(Gtk::Align::CENTER);
    m_shut.add_css_class("tool");
    for (auto* b : {&m_go, &m_shut}) b->set_focus_on_click(false);
    for (Gtk::Widget* w : std::initializer_list<Gtk::Widget*>{&m_label, &m_entry, &m_go, &m_note, &m_shut}) append(*w);

    const auto go = [this] {
        if (!m_go.get_sensitive()) return;
        if (m_entry.get_text().raw() == m_was) { if (on_closed) on_closed(); }
        else if (on_rename) on_rename(m_entry.get_text());
    };
    m_entry.signal_changed().connect([this] {
        m_go.set_sensitive(!m_entry.get_text().empty());
        note("", false);
    });
    m_entry.signal_activate().connect(go);
    m_go.signal_clicked().connect(go);
    m_shut.signal_clicked().connect([this] { if (on_closed) on_closed(); });
}

void RenameBar::open(const std::string& was) {
    m_was = was;
    m_label.set_text("Rename “" + was + "” to");
    m_entry.set_text(was);
    m_entry.set_editable(true);
    m_go.set_sensitive(true);
    note("", false);
    set_visible(true);
    m_entry.grab_focus();   // selects it
}

void RenameBar::busy(const std::string& what) {
    m_entry.set_editable(false);
    m_go.set_sensitive(false);
    note(what, false);
}

void RenameBar::trouble(const std::string& why) {
    m_entry.set_editable(true);
    m_go.set_sensitive(true);
    note(why, true);
}

void RenameBar::note(const std::string& text, bool wrong) {
    m_note.set_text(text);
    m_note.set_tooltip_text(text);
    if (wrong) { m_note.add_css_class("trouble"); m_note.remove_css_class("dim"); }
    else { m_note.add_css_class("dim"); m_note.remove_css_class("trouble"); }
}

}  // namespace naomi
