#include "NoticeBar.hpp"

#include <glibmm/main.h>

namespace naomi {

NoticeBar::NoticeBar(std::string_view name) : widgets::Box(name, Gtk::Orientation::HORIZONTAL, 8), m_buttons(Gtk::Orientation::HORIZONTAL, 6) {
    add_css_class("notice");
    m_text.set_xalign(0.0f);
    m_text.set_hexpand(true);
    m_text.set_wrap(true);
    m_text.set_wrap_mode(Pango::WrapMode::WORD_CHAR);
    m_buttons.set_valign(Gtk::Align::CENTER);
    append(m_text);
    append(m_buttons);
    set_visible(false);
}

void NoticeBar::show(const std::string& what, const std::vector<Choice>& choices) {
    m_text.set_text(what);
    while (auto* c = m_buttons.get_first_child()) m_buttons.remove(*c);
    for (const auto& c : choices) {
        auto b = Gtk::make_managed<Gtk::Button>(c.label);
        b->add_css_class("ghost");
        b->add_css_class("small");
        b->set_tooltip_text(c.tip);
        // From the idle loop: the answer takes this button away, or the whole tab.
        b->signal_clicked().connect([run = c.run] { Glib::signal_idle().connect_once(run); });
        m_buttons.append(*b);
    }
    set_visible(true);
}

void NoticeBar::hush() { set_visible(false); }

}  // namespace naomi
