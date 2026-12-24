#include "EditorPane_source.hpp"

#include <gdkmm/event.h>
#include <glibmm/main.h>

#include <algorithm>

// EditorPane_names.cpp -- a name in the code, and what a language server knows of it:
// shown where the mouse rests or at the caret, and followed with Ctrl and a click.

namespace naomi {

namespace {
constexpr unsigned kRest = 250;     // ms on one name before it is asked about: the mouse crosses many

bool in_name(gunichar c) { return c == '_' || g_unichar_isalnum(c); }
}  // namespace

std::optional<std::pair<int, int>> EditorPane::Source::name_at(GtkTextIter at) const {
    GtkTextIter a = at, b = at;
    while (!gtk_text_iter_starts_line(&a)) {
        GtkTextIter before = a;
        gtk_text_iter_backward_char(&before);
        if (!in_name(gtk_text_iter_get_char(&before))) break;
        a = before;
    }
    while (!gtk_text_iter_ends_line(&b) && in_name(gtk_text_iter_get_char(&b))) gtk_text_iter_forward_char(&b);
    if (gtk_text_iter_equal(&a, &b) || g_unichar_isdigit(gtk_text_iter_get_char(&a))) return std::nullopt;
    return std::pair(gtk_text_iter_get_offset(&a), gtk_text_iter_get_offset(&b));
}

bool EditorPane::Source::at_point(int x, int y, GtkTextIter& it) const {
    auto* tv = GTK_TEXT_VIEW(view);
    int bx = 0, by = 0;
    GdkRectangle seen;
    gtk_text_view_window_to_buffer_coords(tv, GTK_TEXT_WINDOW_WIDGET, x, y, &bx, &by);
    gtk_text_view_get_visible_rect(tv, &seen);
    return bx >= seen.x && gtk_text_view_get_iter_at_position(tv, &it, nullptr, bx, by);
}

int EditorPane::at() const {
    const GtkTextIter it = m->caret();
    return gtk_text_iter_get_offset(&it);
}

std::string EditorPane::part(int from, int to) const {
    GtkTextIter a, b;
    gtk_text_buffer_get_iter_at_offset(m->text(), &a, from);
    gtk_text_buffer_get_iter_at_offset(m->text(), &b, to);
    char* s = gtk_text_buffer_get_text(m->text(), &a, &b, TRUE);
    std::string out(s);
    g_free(s);
    return out;
}

// Asked on every move of the mouse. What isn't known yet is asked for, once the mouse
// has stayed, and set_hover has GTK ask here again.
std::string EditorPane::hover_at(int x, int y) {
    GtkTextIter it;
    const auto name = on_hover && gtk_widget_get_visible(m->strip) && m->at_point(x, y, it) ? m->name_at(it) : std::nullopt;
    if (!name) { m->rest.disconnect(); m->asked = -1; return {}; }
    if (m->hover && m->hover->from <= name->first && name->first < m->hover->to) return m->hover->words;
    if (m->asked == name->first) return {};
    m->asked = name->first;
    m->rest.disconnect();
    m->rest = Glib::signal_timeout().connect([this] { on_hover(m->asked); return false; }, kRest);
    return {};
}

void EditorPane::set_hover(int from, int to, const std::string& words) {
    if (m->asked < 0) return;   // the mouse has moved on
    GtkTextIter it;
    gtk_text_buffer_get_iter_at_offset(m->text(), &it, m->asked);
    const auto name = m->name_at(it);
    if (!name || to < name->first || from > name->second) return;
    m->hover = Source::Name{name->first, name->second, words};
    if (!words.empty()) gtk_widget_trigger_tooltip_query(GTK_WIDGET(m->view));
}

bool EditorPane::explain(const std::string& words) {
    const std::string faults = faults_at(0, 0, true);
    const std::string all = faults + (faults.empty() || words.empty() ? "" : "\n\n") + words;
    if (all.empty()) return false;
    if (!m->bubble) {
        m->bubble = gtk_popover_new();
        gtk_widget_set_parent(m->bubble, GTK_WIDGET(gobj()));
        gtk_popover_set_position(GTK_POPOVER(m->bubble), GTK_POS_BOTTOM);
        m->said = gtk_label_new(nullptr);
        gtk_label_set_wrap(GTK_LABEL(m->said), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(m->said), 80);
        gtk_label_set_xalign(GTK_LABEL(m->said), 0);
        gtk_popover_set_child(GTK_POPOVER(m->bubble), m->said);
        // Any key shuts it. GTK's own Esc does, too, and gives the keyboard back.
        auto* keys = gtk_event_controller_key_new();
        const auto shut = +[](GtkEventControllerKey*, guint, guint, GdkModifierType, gpointer bubble) -> gboolean {
            gtk_popover_popdown(GTK_POPOVER(bubble));
            return TRUE;
        };
        g_signal_connect(keys, "key-pressed", G_CALLBACK(shut), m->bubble);
        gtk_widget_add_controller(m->bubble, keys);
        g_signal_connect_swapped(m->bubble, "closed", G_CALLBACK(+[](EditorPane* pane) { pane->focus_text(); }), this);
    }
    gtk_label_set_text(GTK_LABEL(m->said), all.c_str());
    show_caret();
    auto* tv = GTK_TEXT_VIEW(m->view);
    const GtkTextIter caret = m->caret();
    GdkRectangle at;
    gtk_text_view_get_iter_location(tv, &caret, &at);
    gtk_text_view_buffer_to_window_coords(tv, GTK_TEXT_WINDOW_WIDGET, at.x, at.y, &at.x, &at.y);
    at.width = std::max(at.width, 1);
    gtk_popover_set_pointing_to(GTK_POPOVER(m->bubble), &at);
    gtk_popover_popup(GTK_POPOVER(m->bubble));
    return true;
}

void EditorPane::set_menu(const Glib::RefPtr<Gio::MenuModel>& extra) {
    gtk_text_view_set_extra_menu(GTK_TEXT_VIEW(m->view), extra ? extra->gobj() : nullptr);
}

void EditorPane::watch_names() {
    m->forget = [this] {
        m->rest.disconnect();
        m->hover.reset();
        m->asked = -1;
        m->typing = true;
    };
    m->signals.push_back(g_signal_connect_swapped(m->buffer, "changed", G_CALLBACK(+[](std::function<void()>* f) { (*f)(); }), &m->forget));

    // Before the view hears of it: Ctrl and a click is ours, if it is on a name. A right
    // click goes on to the view, but its menu is about the name under the mouse.
    auto* press = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(press), 0);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(press), GTK_PHASE_CAPTURE);
    const auto pressed = +[](GtkGestureClick* g, int n, double x, double y, gpointer pane) {
        auto& me = *static_cast<EditorPane*>(pane);
        auto& m = *me.m;
        const auto button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(g));
        const auto held = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(g)) & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_ALT_MASK);
        GtkTextIter it, a, b;
        if (n != 1 || !gtk_widget_get_visible(m.strip) || !m.at_point(static_cast<int>(x), static_cast<int>(y), it) || !m.name_at(it)) return;
        if (button == GDK_BUTTON_SECONDARY) {
            if (gtk_text_buffer_get_selection_bounds(m.text(), &a, &b) && gtk_text_iter_in_range(&it, &a, &b)) return;   // it is about the selection
            gtk_text_buffer_place_cursor(m.text(), &it);
        } else if (button == GDK_BUTTON_PRIMARY && held == GDK_CONTROL_MASK && me.on_follow) {
            gtk_gesture_set_state(GTK_GESTURE(g), GTK_EVENT_SEQUENCE_CLAIMED);
            gtk_text_buffer_place_cursor(m.text(), &it);
            me.focus_text();
            me.on_follow();
        }
    };
    g_signal_connect(press, "pressed", G_CALLBACK(pressed), this);
    gtk_widget_add_controller(GTK_WIDGET(m->view), GTK_EVENT_CONTROLLER(press));
}

}  // namespace naomi
