#include "DebugPane.hpp"

#include <giomm/simpleactiongroup.h>
#include <glibmm/variant.h>
#include <gtkmm/eventcontrollerkey.h>

#include <utility>

namespace naomi {

DebugPane::DebugPane(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::VERTICAL, 6),
      program("shell.debug.program"),
      vars("shell.debug.vars"),
      calls("shell.debug.calls"),
      m_row("shell.debug.row", Gtk::Orientation::HORIZONTAL, 6),
      m_split("shell.debug.split", Gtk::Orientation::HORIZONTAL),
      m_looks("shell.debug.looks", Gtk::Orientation::HORIZONTAL),
      m_line("shell.debug.line"),
      m_built("shell.debug.built"),
      m_start("shell.debug.start", "Continue"),   // the longer of its two names: the row is made for it
      m_pause("shell.debug.pause", "Pause"),
      m_over("shell.debug.over", "Over"),
      m_into("shell.debug.into", "Into"),
      m_out("shell.debug.out", "Out"),
      m_stop("shell.debug.stop", "Stop"),
      m_shut("shell.debug.shut"),
      m_note("shell.debug.note") {
    add_css_class("terminal-pane");
    add_css_class("debug-pane");
    set_visible(false);
    set_size_request(-1, 150);

    m_line.set_hexpand(true);
    m_line.set_width_chars(12);
    m_line.set_placeholder_text("./build/program and what it is given");
    m_built.set_icon_name("pan-down-symbolic");
    m_built.set_tooltip_text("The programs built here");
    m_built.set_has_frame(false);
    m_built.set_valign(Gtk::Align::CENTER);
    m_built.add_css_class("tool");
    m_built.set_menu_model(m_list);

    const struct { widgets::Button& b; const char* tip; Press press; } all[] = {
        {m_start, "Start it, or let it go on (F5)", Press::Start},
        {m_pause, "Stop where it is now (F6)", Press::Pause},
        {m_over, "To the next line (F10)", Press::Over},
        {m_into, "Into the function called here (F11)", Press::Into},
        {m_out, "To where this function returns (Shift+F11)", Press::Out},
        {m_stop, "End the program (Shift+F5)", Press::Stop},
    };
    for (const auto& [button, tip, press] : all) {
        button.add_css_class("ghost");
        button.add_css_class("small");
        button.set_valign(Gtk::Align::CENTER);
        button.set_focus_on_click(false);
        button.set_tooltip_text(tip);
        button.signal_clicked().connect([this, p = press] { if (on_press) on_press(p); });
    }
    m_start.set_size_request(88, -1);   // "Start" and "Continue": the rest of the row stays where it is
    m_shut.set_icon_name("window-close-symbolic");
    m_shut.set_tooltip_text("Hide (Esc). What runs goes on");
    m_shut.set_has_frame(false);
    m_shut.set_valign(Gtk::Align::CENTER);
    m_shut.add_css_class("tool");
    for (Gtk::Widget* w : std::initializer_list<Gtk::Widget*>{&m_line, &m_built, &m_start, &m_pause, &m_over, &m_into, &m_out, &m_stop, &m_shut})
        m_row.append(*w);
    append(m_row);
    m_note.set_xalign(0.0f);
    m_note.set_margin_start(8);
    m_note.set_ellipsize(Pango::EllipsizeMode::END);
    append(m_note);
    program.set_size_request(120, -1);
    vars.set_size_request(170, -1);
    calls.set_size_request(110, -1);
    m_looks.set_start_child(vars);
    m_looks.set_end_child(calls);
    m_split.set_start_child(program);
    m_split.set_end_child(m_looks);
    for (auto* p : {&m_split, &m_looks}) {
        p->set_shrink_start_child(false);
        p->set_shrink_end_child(false);
    }
    m_split.set_vexpand(true);
    append(m_split);
    signal_map().connect([this] {
        if (std::exchange(m_shared, true)) return;
        m_split.add_tick_callback([this](const Glib::RefPtr<Gdk::FrameClock>&) {
            const int width = m_split.get_width();
            if (width <= 0) return true;     // it has none before it is laid out
            m_split.set_position(width * 30 / 100);
            m_looks.set_position(width * 45 / 100);
            return false;
        });
    });

    m_line.signal_activate().connect([this] { if (on_press) on_press(Press::Start); });
    vars.on_closed = calls.on_closed = [this] { if (on_closed) on_closed(); };
    m_shut.signal_clicked().connect([this] { if (on_closed) on_closed(); });
    auto group = Gio::SimpleActionGroup::create();
    group->add_action_with_parameter("choose", Glib::Variant<Glib::ustring>::variant_type(), [this](const Glib::VariantBase& v) {
        set_line(Glib::VariantBase::cast_dynamic<Glib::Variant<Glib::ustring>>(v).get());
        focus_line();
    });
    insert_action_group("debugpane", group);
    m_built.set_create_popup_func([this] { list_built(); });

    auto keys = Gtk::EventControllerKey::create();   // Esc is the program's own, in its terminal
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect([this](guint k, guint, Gdk::ModifierType) {
        if (k != GDK_KEY_Escape) return false;
        if (on_closed) on_closed();
        return true;
    }, false);
    m_line.add_controller(keys);
    paint(Look::None);
}

void DebugPane::list_built() {
    m_list->remove_all();
    const auto all = built ? built() : std::vector<std::string>{};
    for (const auto& p : all) {
        std::string label;   // a menu reads _ as "underline the next letter"
        for (const char c : p) label += c == '_' ? std::string("__") : std::string(1, c);
        auto item = Gio::MenuItem::create(label, "");
        item->set_action_and_target("debugpane.choose", Glib::Variant<Glib::ustring>::create(p));
        m_list->append_item(item);
    }
    if (all.empty()) m_list->append("Nothing is built here yet", "debugpane.nothing");
}

void DebugPane::paint(Look look) {
    const bool on = look != Look::None, still = look == Look::Stopped;
    m_start.set_label(on ? "Continue" : "Start");
    m_start.set_sensitive(!on || still);
    m_pause.set_sensitive(look == Look::Running);
    for (auto* b : {&m_over, &m_into, &m_out}) b->set_sensitive(still);
    m_stop.set_sensitive(on);
    m_line.set_editable(!on);
    m_built.set_sensitive(!on);
}

void DebugPane::note(const std::string& text, bool bad) {
    char* made = g_utf8_make_valid(text.data(), static_cast<gssize>(text.size()));
    m_note.set_text(made);
    m_note.set_tooltip_text(made);
    g_free(made);
    if (bad) m_note.add_css_class("trouble"); else m_note.remove_css_class("trouble");
}

std::string DebugPane::line() const { return m_line.get_text(); }
void DebugPane::set_line(const std::string& line) { if (line != m_line.get_text().raw()) m_line.set_text(line); }
void DebugPane::focus_line() { m_line.grab_focus(); m_line.set_position(-1); }
bool DebugPane::in_line() const { return gtk_widget_get_state_flags(GTK_WIDGET(m_line.gobj())) & GTK_STATE_FLAG_FOCUS_WITHIN; }

}  // namespace naomi
