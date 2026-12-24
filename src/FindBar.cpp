#include "FindBar.hpp"

#include <glibmm/main.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/root.h>

namespace naomi {

SearchSwitches::SearchSwitches(const std::string& name)
    : cases(name + ".cases", "Aa"), word(name + ".word", "W"), regex(name + ".regex", ".*") {
    const auto dress = [](widgets::ToggleButton& b, const char* tip) {
        b.set_tooltip_text(tip);
        b.set_has_frame(false);
        b.set_focus_on_click(false);   // the keyboard stays in the box
        b.set_valign(Gtk::Align::CENTER);
        b.add_css_class("switch");
    };
    dress(cases, "Capitals matter");
    dress(word, "Whole words only");
    dress(regex, "Regular expression: \\1 in the replacement is its first group");
}

void SearchSwitches::add_to(Gtk::Box& box) {
    box.append(cases);
    box.append(word);
    box.append(regex);
}

void SearchSwitches::read(core::Query& q) const {
    q.cases = cases.get_active();
    q.word = word.get_active();
    q.regex = regex.get_active();
}

void SearchSwitches::on_change(const std::function<void()>& f) {
    for (auto* b : {&cases, &word, &regex}) b->signal_toggled().connect(f);
}

FindBar::FindBar(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::VERTICAL, 6),
      m_find_row("shell.find.row", Gtk::Orientation::HORIZONTAL, 6),
      m_with_row("shell.find.with_row", Gtk::Orientation::HORIZONTAL, 6),
      m_what("shell.find.what"),
      m_with("shell.find.with"),
      m_switches("shell.find"),
      m_note("shell.find.note"),
      m_prev("shell.find.prev"),
      m_next("shell.find.next"),
      m_shut("shell.find.shut"),
      m_one("shell.find.replace", "Replace"),
      m_all("shell.find.replace_all", "Replace All") {
    add_css_class("find-bar");
    set_visible(false);

    m_what.set_placeholder_text("Find");
    m_what.set_hexpand(true);
    m_with.set_placeholder_text("Replace with");
    m_with.set_hexpand(true);
    m_note.set_xalign(1.0f);
    m_note.set_width_chars(14);
    m_note.set_ellipsize(Pango::EllipsizeMode::END);
    m_note.set_max_width_chars(48);
    m_note.add_css_class("numeric");
    m_note.add_css_class("dim");

    const auto icon = [](widgets::Button& b, const char* image, const char* tip) {
        b.set_icon_name(image);
        b.set_tooltip_text(tip);
        b.set_has_frame(false);
        b.set_focus_on_click(false);
        b.set_valign(Gtk::Align::CENTER);
        b.add_css_class("tool");
    };
    icon(m_prev, "go-up-symbolic", "Previous (Shift+F3, or Shift+Enter)");
    icon(m_next, "go-down-symbolic", "Next (F3, or Enter)");
    icon(m_shut, "window-close-symbolic", "Close (Esc)");
    m_find_row.append(m_what);
    m_switches.add_to(m_find_row);
    m_find_row.append(m_note);
    m_find_row.append(m_prev);
    m_find_row.append(m_next);
    m_find_row.append(m_shut);
    append(m_find_row);

    for (auto* b : {&m_one, &m_all}) {
        b->add_css_class("ghost");
        b->add_css_class("small");
        b->set_focus_on_click(false);
        b->set_valign(Gtk::Align::CENTER);
    }
    m_one.set_tooltip_text("Replace this one and go to the next (Enter)");
    m_all.set_tooltip_text("Replace every one in this file (Ctrl+Enter)");
    m_with_row.append(m_with);
    m_with_row.append(m_one);
    m_with_row.append(m_all);
    append(m_with_row);

    m_what.signal_changed().connect([this] { if (get_visible() && on_query) on_query(); });
    m_switches.on_change([this] { if (get_visible() && on_query) on_query(); });
    m_prev.signal_clicked().connect([this] { if (on_step) on_step(-1); });
    m_next.signal_clicked().connect([this] { if (on_step) on_step(1); });
    m_shut.signal_clicked().connect([this] { if (on_closed) on_closed(); });
    m_one.signal_clicked().connect([this] { if (on_replace) on_replace(false); });
    m_all.signal_clicked().connect([this] { if (on_replace) on_replace(true); });

    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect([this](guint k, guint, Gdk::ModifierType state) {
        const bool shift = (state & Gdk::ModifierType::SHIFT_MASK) != Gdk::ModifierType{};
        const bool ctrl  = (state & Gdk::ModifierType::CONTROL_MASK) != Gdk::ModifierType{};
        if (k == GDK_KEY_Escape) {
            if (on_closed) on_closed();
            return true;
        }
        auto* root = get_root();
        auto* focus = root ? root->get_focus() : nullptr;
        if (k == GDK_KEY_Tab && !shift && !ctrl && m_with_row.get_visible() && focus && focus->is_ancestor(m_what)) {
            m_with.grab_focus();   // the switches come after
            return true;
        }
        if (k != GDK_KEY_Return && k != GDK_KEY_KP_Enter) return false;
        if (focus && focus->is_ancestor(m_with)) { if (on_replace) on_replace(ctrl); return true; }
        if (focus && focus->is_ancestor(m_what)) { if (on_step) on_step(shift ? -1 : 1); return true; }
        return false;   // a button: its own
    }, false);
    add_controller(keys);
}

void FindBar::open(bool replace, const std::string& selected) {
    const bool was = get_visible();
    set_visible(true);
    m_with_row.set_visible(replace);
    if (!selected.empty() && selected != m_what.get_text().raw()) m_what.set_text(selected);
    else if (!was && on_query) on_query();
    m_what.grab_focus();   // selects it all: typing starts afresh
}

void FindBar::shut() { set_visible(false); }

core::Query FindBar::query() const {
    core::Query q;
    q.what = m_what.get_text();
    m_switches.read(q);
    return q;
}

void FindBar::show_count(int at, int count) {
    m_what.remove_css_class("nothing");
    m_note.remove_css_class("trouble");
    m_note.set_tooltip_text("");
    const bool blank = m_what.get_text().empty();
    std::string text;
    if (blank) text = "";
    else if (count < 0) text = "…";
    else if (count == 0) text = "Not found";
    else text = (at > 0 ? std::to_string(at) + " of " : "") + std::to_string(count) + (at > 0 || count > 1 ? "" : " match");
    if (at <= 0 && count > 1) text += " matches";
    m_note.set_text(text);
    if (count == 0 && !blank) m_what.add_css_class("nothing");
    for (auto* b : {&m_prev, &m_next, &m_one, &m_all}) b->set_sensitive(!blank && count != 0);
}

void FindBar::show_trouble(const std::string& what) {
    m_what.add_css_class("nothing");
    m_note.add_css_class("trouble");
    m_note.set_text(what);
    m_note.set_tooltip_text(what);
    for (auto* b : {&m_prev, &m_next, &m_one, &m_all}) b->set_sensitive(false);
}

}  // namespace naomi
