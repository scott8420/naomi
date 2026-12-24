#include "InfoPane.hpp"

#include "Names.hpp"

#include <gtkmm/eventcontrollerkey.h>

#include <algorithm>

namespace naomi {

namespace {
void wraps(Gtk::Label& l) {   // at the panel's width, never its reason to be wider
    l.set_xalign(0.0f);
    l.set_wrap(true);
    l.set_wrap_mode(Pango::WrapMode::WORD_CHAR);
    l.set_hexpand(true);
    l.set_selectable(true);
}

// The same rows, whatever they say now.
bool alike(const core::Info& a, const core::Info& b) {
    return std::equal(a.sections.begin(), a.sections.end(), b.sections.begin(), b.sections.end(), [](const auto& x, const auto& y) {
        return x.title == y.title && std::equal(x.rows.begin(), x.rows.end(), y.rows.begin(), y.rows.end(),
                                                [](const auto& p, const auto& q) { return p.name == q.name; });
    });
}
}  // namespace

InfoPane::InfoPane(std::string_view name)
    : widgets::Revealer(name),
      m_panel("shell.info.panel", Gtk::Orientation::VERTICAL),
      m_head("shell.info.head", Gtk::Orientation::HORIZONTAL, 2),
      m_list("shell.info.list", Gtk::Orientation::VERTICAL, 6),
      m_title("shell.info.title"),
      m_name("shell.info.name"),
      m_note("shell.info.note"),
      m_shut("shell.info.close"),
      m_scroller("shell.info.scroller") {
    set_transition_type(Gtk::RevealerTransitionType::SLIDE_LEFT);
    set_transition_duration(180);
    set_reveal_child(false);

    m_title.set_text("INFO");
    m_title.set_xalign(0.0f);
    m_title.set_hexpand(true);
    m_title.add_css_class("section");
    m_shut.set_icon_name("window-close-symbolic");
    m_shut.set_tooltip_text("Close (Esc)");
    m_shut.set_has_frame(false);
    m_shut.add_css_class("tool");
    m_shut.signal_clicked().connect([this] { if (on_closed) on_closed(); });
    m_head.add_css_class("info-head");
    m_head.append(m_title);
    m_head.append(m_shut);
    m_panel.append(m_head);

    wraps(m_name);
    m_name.add_css_class("info-name");
    wraps(m_note);
    m_note.add_css_class("dim");
    m_list.add_css_class("info-list");
    m_scroller.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_scroller.set_vexpand(true);
    m_scroller.set_child(m_list);
    m_panel.append(m_scroller);
    m_panel.add_css_class("info-pane");
    m_panel.set_size_request(290, -1);
    set_hexpand(false);   // the labels would like it to, and it would keep half of the text's room
    set_child(m_panel);

    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect([this](guint key, guint, Gdk::ModifierType) {
        if (key != GDK_KEY_Escape) return false;
        if (on_closed) on_closed();
        return true;
    }, false);
    m_panel.add_controller(keys);
    build();
}

void InfoPane::pull(bool out) { set_reveal_child(out); }

void InfoPane::show(const core::Info& info) {
    if (info == m_info) return;   // what you have marked to copy stays marked
    const bool same_file = info.name == m_info.name, same_rows = alike(info, m_info);
    m_info = info;
    if (!same_rows) build();
    m_name.set_text(info.name.empty() ? "No file is selected" : shown(info.name));
    m_note.set_text(info.note);
    m_note.set_visible(!info.note.empty());
    std::size_t i = 0;
    for (const auto& s : m_info.sections)
        for (const auto& r : s.rows) {
            const Glib::ustring text = shown(r.value);
            if (m_values[i]->get_text() != text) m_values[i]->set_text(text);
            ++i;
        }
    if (!same_file) m_scroller.get_vadjustment()->set_value(0);
}

void InfoPane::build() {
    m_values.clear();
    while (auto* w = m_list.get_first_child()) m_list.remove(*w);
    m_list.append(m_name);
    m_list.append(m_note);
    m_note.set_visible(!m_info.note.empty());
    if (m_info.name.empty()) m_name.set_text("No file is selected");
    for (const auto& s : m_info.sections) {
        auto title = Gtk::make_managed<Gtk::Label>(s.title);
        title->set_xalign(0.0f);
        title->add_css_class("info-title");
        m_list.append(*title);
        auto grid = Gtk::make_managed<Gtk::Grid>();
        grid->set_column_spacing(12);
        grid->set_row_spacing(4);
        int at = 0;
        for (const auto& r : s.rows) {
            auto name = Gtk::make_managed<Gtk::Label>(r.name);
            name->set_xalign(0.0f);
            name->set_valign(Gtk::Align::START);
            name->set_size_request(92, -1);
            name->add_css_class("dim");
            auto value = Gtk::make_managed<Gtk::Label>();
            wraps(*value);
            grid->attach(*name, 0, at);
            grid->attach(*value, 1, at++);
            m_values.push_back(value);
        }
        m_list.append(*grid);
    }
}

}  // namespace naomi
