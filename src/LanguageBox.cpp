#include "LanguageBox.hpp"
#include "core/Languages.hpp"

#include <glibmm/main.h>
#include <gtkmm/adjustment.h>
#include <gtkmm/eventcontrollerfocus.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/listboxrow.h>

#include <algorithm>

namespace naomi {

LanguageBox::LanguageBox(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::VERTICAL, 6),
      m_entry("shell.language.entry"),
      m_scroller("shell.language.scroller") {
    add_css_class("quick-open");
    set_halign(Gtk::Align::CENTER);
    set_valign(Gtk::Align::START);
    set_margin_top(12);
    set_size_request(380, -1);
    set_visible(false);

    m_entry.set_placeholder_text("Colour this file as");
    m_list.set_name("shell.language.list");
    m_list.set_selection_mode(Gtk::SelectionMode::BROWSE);
    m_list.set_activate_on_single_click(true);
    m_list.set_focusable(false);
    m_scroller.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_scroller.set_propagate_natural_height(true);
    m_scroller.set_max_content_height(380);
    m_scroller.set_focusable(false);
    m_scroller.set_child(m_list);
    append(m_entry);
    append(m_scroller);

    m_entry.signal_changed().connect([this] { if (get_visible()) find(); });
    m_entry.signal_activate().connect([this] {
        auto* row = m_list.get_selected_row();
        choose(row ? row->get_index() : -1);
    });
    m_list.signal_row_activated().connect([this](Gtk::ListBoxRow* row) { choose(row->get_index()); });

    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect([this](guint k, guint, Gdk::ModifierType) {
        const auto* now = m_list.get_selected_row();
        const int at = now ? now->get_index() : -1;
        switch (k) {
            case GDK_KEY_Down: case GDK_KEY_KP_Down: select(at + 1); return true;
            case GDK_KEY_Up: case GDK_KEY_KP_Up:     select(at - 1); return true;
            case GDK_KEY_Page_Down: select(at + 8); return true;
            case GDK_KEY_Page_Up:   select(at - 8); return true;
            case GDK_KEY_Escape:    stop(); if (on_closed) on_closed(); return true;
            default: return false;
        }
    }, false);
    add_controller(keys);

    auto focus = Gtk::EventControllerFocus::create();
    focus->signal_leave().connect([this] { stop(); });
    add_controller(focus);
}

void LanguageBox::start(const std::vector<Named>& languages, const std::string& by_name, const std::string& chosen) {
    m_all = {{"By name: " + by_name, ""}, {"Plain text", core::Languages::kPlain}};
    m_all.insert(m_all.end(), languages.begin(), languages.end());
    m_chosen = chosen;
    m_entry.set_text("");
    set_visible(true);
    m_entry.grab_focus();
    find();
}

void LanguageBox::stop() { set_visible(false); }

void LanguageBox::find() {
    m_shown = core::matching_names(m_all, m_entry.get_text());
    while (auto* row = m_list.get_first_child()) m_list.remove(*row);
    int now = 0;
    for (std::size_t i = 0; i < m_shown.size(); ++i) {
        const auto& [name, id] = m_all[m_shown[i]];
        if (m_entry.get_text().empty() && id == m_chosen) now = static_cast<int>(i);
        auto* label = Gtk::make_managed<Gtk::Label>(name);
        label->set_xalign(0.0f);
        label->set_ellipsize(Pango::EllipsizeMode::END);
        auto* row = Gtk::make_managed<Gtk::ListBoxRow>();
        row->set_child(*label);
        row->set_focusable(false);
        m_list.append(*row);
    }
    m_scroller.set_visible(!m_shown.empty());
    m_scroller.get_vadjustment()->set_value(0);
    select(now);
    if (now > 0) Glib::signal_idle().connect_once(sigc::track_object([this, now] { if (get_visible()) select(now); }, *this));   // once the rows have a height
}

void LanguageBox::select(int to) {
    if (m_shown.empty()) return;
    auto* row = m_list.get_row_at_index(std::clamp(to, 0, static_cast<int>(m_shown.size()) - 1));
    if (!row) return;
    m_list.select_row(*row);
    double x = 0, y = 0;   // the keyboard stays in the box, so nothing scrolls by itself
    row->translate_coordinates(m_list, 0, 0, x, y);
    m_scroller.get_vadjustment()->clamp_page(y, y + row->get_height());
}

void LanguageBox::choose(int row) {
    if (row < 0 || static_cast<std::size_t>(row) >= m_shown.size()) return;
    const auto [name, id] = m_all[m_shown[static_cast<std::size_t>(row)]];
    stop();
    if (on_choose) on_choose(id.empty() ? std::nullopt : std::optional(id), name);
    if (on_closed) on_closed();
}

}  // namespace naomi
