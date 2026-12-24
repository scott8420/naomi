#include "ComparePane.hpp"

#include "Names.hpp"

#include <glibmm/main.h>
#include <gtkmm/adjustment.h>
#include <gtkmm/eventcontrollerfocus.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/eventcontrollerscroll.h>
#include <gtkmm/gestureclick.h>
#include <gtkmm/root.h>

#include <cmath>
#include <utility>

namespace naomi {

ComparePane::ComparePane(const std::string& name)
    : widgets::Box(name, Gtk::Orientation::VERTICAL),
      m_bar(name + ".bar", Gtk::Orientation::HORIZONTAL, 2),
      m_sides(name + ".sides", Gtk::Orientation::HORIZONTAL),
      m_left(name + ".left", Gtk::Orientation::VERTICAL),
      m_right(name + ".right", Gtk::Orientation::VERTICAL),
      m_note(name + ".note"),
      m_count(name + ".count"),
      m_was_title(name + ".was_title"),
      m_now_title(name + ".now_title"),
      m_prev(name + ".prev"),
      m_next(name + ".next"),
      m_shut(name + ".shut"),
      m_was(name + ".was"),
      m_now(name + ".now"),
      m_lead(&m_now) {
    add_css_class("compare");
    m_bar.add_css_class("compare-bar");
    m_note.set_xalign(0.0f);
    m_note.set_hexpand(true);
    m_note.set_ellipsize(Pango::EllipsizeMode::END);
    m_count.add_css_class("numeric");
    m_count.set_margin_end(6);
    const auto dress = [](Gtk::Button& b, const char* icon, const char* tip) {
        b.set_icon_name(icon);
        b.set_tooltip_text(tip);
        b.set_has_frame(false);
        b.set_focus_on_click(false);
        b.add_css_class("tool");
    };
    dress(m_prev, "go-up-symbolic", "Previous change (Alt+↑)");
    dress(m_next, "go-down-symbolic", "Next change (Alt+↓)");
    dress(m_shut, "window-close-symbolic", "Back to the text (Esc). Enter goes to this line in it");
    m_prev.signal_clicked().connect([this] { step(-1); });
    m_next.signal_clicked().connect([this] { step(1); });
    m_shut.signal_clicked().connect([this] { if (on_closed) on_closed(); });
    for (Gtk::Widget* w : std::initializer_list<Gtk::Widget*>{&m_note, &m_count, &m_prev, &m_next, &m_shut}) m_bar.append(*w);
    append(m_bar);

    for (auto [side, title, pane] : {std::tuple(&m_left, &m_was_title, &m_was), {&m_right, &m_now_title, &m_now}}) {
        title->set_xalign(0.0f);
        title->set_ellipsize(Pango::EllipsizeMode::END);
        title->add_css_class("compare-title");
        side->append(*title);
        side->append(*pane);
        m_sides.append(*side);

        // Whichever was touched last leads. Before the pane itself hears of it.
        const auto touched = [this, p = pane] { lead(*p); };
        auto wheel = Gtk::EventControllerScroll::create();
        wheel->set_flags(Gtk::EventControllerScroll::Flags::BOTH_AXES);
        wheel->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
        wheel->signal_scroll().connect([touched](double, double) { touched(); return false; }, false);
        side->add_controller(wheel);
        auto press = Gtk::GestureClick::create();
        press->set_button(0);
        press->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
        press->signal_pressed().connect([touched](int, double, double) { touched(); });
        side->add_controller(press);
        auto focus = Gtk::EventControllerFocus::create();
        focus->signal_enter().connect(touched);
        side->add_controller(focus);

        pane->on_scroll = [this, p = pane] { if (p == m_lead) follow(); };
        pane->on_caret  = [this, p = pane] { if (!m_loading && p == m_lead) place(p->line()); };
        pane->on_zoom   = [this](int by) { if (on_zoom) on_zoom(by); };
        pane->get_hadjustment()->signal_value_changed().connect([this, p = pane] {
            if (p == m_lead) other().get_hadjustment()->set_value(p->get_hadjustment()->get_value());
        });
        // GTK measures a long text bit by bit, and the follower may be behind.
        pane->get_vadjustment()->signal_changed().connect([this] {
            if (!m_soon.connected()) m_soon = Glib::signal_idle().connect([this] { follow(); return false; });
        });
    }
    m_right.add_css_class("compare-right");
    m_sides.set_homogeneous(true);
    m_sides.set_vexpand(true);
    append(m_sides);

    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);   // in the text Alt+Down moves lines
    keys->signal_key_pressed().connect([this](guint key, guint, Gdk::ModifierType state) {
        const auto held = state & (Gdk::ModifierType::CONTROL_MASK | Gdk::ModifierType::SHIFT_MASK | Gdk::ModifierType::ALT_MASK);
        if (held == Gdk::ModifierType::ALT_MASK && (key == GDK_KEY_Down || key == GDK_KEY_Up)) { step(key == GDK_KEY_Down ? 1 : -1); return true; }
        if (held != Gdk::ModifierType{}) return false;
        if (key == GDK_KEY_Escape) { if (on_closed) on_closed(); return true; }
        auto* w = get_root() ? get_root()->get_focus() : nullptr;
        const bool in_text = w && w->is_ancestor(m_sides);   // Enter on a button presses it
        if ((key == GDK_KEY_Return || key == GDK_KEY_KP_Enter) && in_text && m_c) {
            if (on_edit) on_edit(core::line_now(*m_c, m_row));
            return true;
        }
        return false;
    }, false);
    add_controller(keys);
}

ComparePane::~ComparePane() { m_soon.disconnect(); }

void ComparePane::show(std::shared_ptr<const core::Comparison> c, const Look& look) {
    if (m_c && *m_c == *c) return;
    const int line = m_c ? core::line_now(*m_c, m_row) : 0;
    m_c = std::move(c);
    m_loading = true;
    m_was.show_side(m_c->was, false, look.plain);
    m_now.show_side(m_c->now, true, look.plain);
    m_was.set_language_for(look.path, look.language);
    m_now.set_language_for(look.path, look.language);
    m_loading = false;
    go_to(line ? core::row_of_line(*m_c, line) : m_c->changes.empty() ? 1 : m_c->changes.front().row);
}

void ComparePane::set_titles(const std::string& was, const std::string& now, const std::string& note) {
    m_was_title.set_text(shown(was));
    m_now_title.set_text(shown(now));
    m_note.set_text(shown(note));
    m_note.set_tooltip_text(shown(note));
}

void ComparePane::step(int by) {
    if (!m_c) return;
    if (const int i = core::next_change(*m_c, m_row, by); i >= 0) go_to(m_c->changes[static_cast<std::size_t>(i)].row);
}

void ComparePane::go_to(int row) {
    m_loading = true;
    other().go_to(row, 1);   // its caret too, for when the keyboard goes there
    m_loading = false;
    m_lead->go_to(row, 1);
    place(row);
    follow();
}

void ComparePane::place(int row) {
    m_row = row;
    const auto n = m_c->changes.size();
    const int at = core::change_at(*m_c, row);
    m_count.set_text(n == 0 ? "No changes" : at >= 0 ? std::to_string(at + 1) + " of " + std::to_string(n) + (n == 1 ? " change" : " changes")
                                                     : std::to_string(n) + (n == 1 ? " change" : " changes"));
    m_prev.set_sensitive(core::next_change(*m_c, row, -1) >= 0);
    m_next.set_sensitive(core::next_change(*m_c, row, 1) >= 0);
    std::vector<core::LineChange> bar;   // the margin says which one it is
    if (at >= 0) bar.push_back({m_c->changes[static_cast<std::size_t>(at)].row, m_c->changes[static_cast<std::size_t>(at)].rows, 1});
    m_was.set_changes(bar);
    m_now.set_changes(bar);
}

void ComparePane::lead(EditorPane& pane) {
    if (m_lead == &pane) return;
    m_lead = &pane;
    if (m_c) place(pane.line());
}

void ComparePane::follow() {
    if (!m_c || m_loading) return;
    auto at = m_lead->place();
    const auto tall = [](EditorPane& p) { return p.get_vadjustment()->get_upper(); };
    if (std::abs(tall(m_was) - tall(m_now)) < 1) at.line = 0;   // to the pixel. Else by the row: a letter from another font is taller, or GTK is still measuring
    at.tail = 0;
    other().scroll_to(at);
}

void ComparePane::focus_text() { m_lead->focus_text(); }

void ComparePane::wear() {
    m_was.wear();
    m_now.wear();
}

void ComparePane::resize(const std::function<void()>& change) { m_lead->resize(change); }

}  // namespace naomi
