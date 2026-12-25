#include "VarsPane.hpp"

#include <gdkmm/clipboard.h>
#include <giomm/simpleactiongroup.h>
#include <glibmm/main.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/gestureclick.h>
#include <gtkmm/listitem.h>
#include <gtkmm/signallistitemfactory.h>

#include <algorithm>
#include <utility>

namespace naomi {

namespace {
using Var = core::Dap::Var;
using Kind = Var::Kind;

Glib::ustring text_of(const std::string& s) {   // from a program, for a widget that takes only UTF-8
    char* made = g_utf8_make_valid(s.data(), static_cast<gssize>(s.size()));
    Glib::ustring out(made);
    g_free(made);
    return out;
}
bool same_row(const Var& a, const Var& b) { return a.path == b.path && a.kind == b.kind && a.depth == b.depth; }
}  // namespace

class VarsPane::Item : public Glib::Object {
public:
    static Glib::RefPtr<Item> create(const Var& v) { return Glib::make_refptr_for_instance(new Item(v)); }
    Var var;
private:
    explicit Item(const Var& v) : var(v) {}
};

struct VarsPane::Line {
    Gtk::Box    box{Gtk::Orientation::HORIZONTAL, 0};
    Gtk::Image  arrow;
    Gtk::Label  name, value;
    Gtk::Button away;
    Glib::RefPtr<Item> item;
};

VarsPane::VarsPane(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::VERTICAL, 6),
      m_new("shell.debug.vars.new"),
      m_scroller("shell.debug.vars.scroller") {
    m_new.set_placeholder_text("Watch: a name, p->next, v[3] + 1");
    m_new.set_tooltip_text("Its value is shown at each stop (Enter). It only looks: it can't change the program or call its functions");
    m_new.set_width_chars(10);
    append(m_new);
    build_list();
    m_new.signal_activate().connect([this] {
        std::string what = m_new.get_text();
        const auto from = what.find_first_not_of(" \t"), to = what.find_last_not_of(" \t");
        if (from == std::string::npos) return;
        m_new.set_text("");
        m_added = what.substr(from, to - from + 1);
        if (on_watch) on_watch(m_added);
    });

    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect([this](guint k, guint, Gdk::ModifierType) {
        if (k != GDK_KEY_Escape || m_popover.get_visible()) return false;
        if (on_closed) on_closed();
        return true;
    }, false);
    add_controller(keys);
}

VarsPane::~VarsPane() {
    m_back.disconnect();
    m_popover.unparent();
    m_list.set_factory({});
}

void VarsPane::build_list() {
    m_items = Gio::ListStore<Item>::create();
    m_selection = Gtk::SingleSelection::create(m_items);
    m_selection->set_autoselect(false);
    m_selection->set_can_unselect(true);

    auto factory = Gtk::SignalListItemFactory::create();
    factory->signal_setup().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        auto* line = new Line;
        line->arrow.set_pixel_size(12);
        line->arrow.set_margin_end(6);
        line->name.add_css_class("name");
        line->name.set_ellipsize(Pango::EllipsizeMode::END);
        line->name.set_max_width_chars(28);
        line->name.set_margin_end(12);
        line->value.set_hexpand(true);
        line->value.set_xalign(0.0f);
        line->value.set_ellipsize(Pango::EllipsizeMode::END);
        for (auto* l : {&line->name, &line->value}) l->set_single_line_mode(true);
        line->away.set_icon_name("window-close-symbolic");
        line->away.set_tooltip_text("Don't watch it any more (Delete)");
        line->away.set_has_frame(false);
        line->away.set_focusable(false);
        line->away.add_css_class("tool");
        line->away.add_css_class("away");
        for (Gtk::Widget* w : std::initializer_list<Gtk::Widget*>{&line->arrow, &line->name, &line->value, &line->away}) line->box.append(*w);
        line->away.signal_clicked().connect([this, line] { if (line->item && on_unwatch) on_unwatch(line->item->var.name); });
        auto click = Gtk::GestureClick::create();
        click->set_button(GDK_BUTTON_PRIMARY);
        click->signal_released().connect([this, line](int n, double, double) {
            if (n != 1 || !line->item) return;   // a double click is one press
            const auto [found, at] = m_items->find(line->item);
            if (found) press(at);
        });
        line->box.add_controller(click);
        auto right = Gtk::GestureClick::create();
        right->set_button(GDK_BUTTON_SECONDARY);
        right->signal_pressed().connect([this, line](int, double x, double y) { menu_at(*line, x, y); });
        line->box.add_controller(right);
        li->set_child(line->box);
        m_lines[&line->box] = line;
    });
    factory->signal_bind().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        const auto it = m_lines.find(li->get_child());
        if (it == m_lines.end()) return;
        it->second->item = std::dynamic_pointer_cast<Item>(li->get_item());
        paint(*it->second);
    });
    factory->signal_unbind().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        const auto it = m_lines.find(li->get_child());
        if (it != m_lines.end()) it->second->item.reset();
    });
    factory->signal_teardown().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        const auto it = m_lines.find(li->get_child());
        if (it == m_lines.end()) return;
        auto* line = it->second;
        m_lines.erase(it);
        li->unset_child();
        delete line;
    });
    m_list.set_name("shell.debug.vars.list");
    m_list.set_model(m_selection);
    m_list.set_factory(factory);
    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect([this](guint k, guint, Gdk::ModifierType s) { return key(k, s); }, false);
    m_list.add_controller(keys);
    m_scroller.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_scroller.set_vexpand(true);
    m_scroller.set_child(m_list);
    append(m_scroller);

    auto group = Gio::SimpleActionGroup::create();
    group->add_action("copy", [this] { copy(chosen()); });
    group->add_action("watch", [this] { if (const auto i = chosen(); i && on_watch) on_watch(i->var.name); });
    group->add_action("unwatch", [this] { if (const auto i = chosen(); i && on_unwatch) on_unwatch(i->var.name); });
    insert_action_group("vars", group);
    m_popover.set_menu_model(m_menu);
    m_popover.set_has_arrow(false);
    m_popover.set_halign(Gtk::Align::START);
    m_popover.set_parent(*this);
    m_popover.signal_closed().connect([this] {
        for (const auto& [_, line] : m_lines) if (line->item) paint(*line);
        // So that Delete and Ctrl+C mean this row, and not the text. Later: a menu that
        // closes gives the keyboard to whoever had it.
        m_back = Glib::signal_idle().connect([this] { focus_chosen(); return false; });
    });
}

void VarsPane::paint(Line& line) {
    const auto& v = line.item->var;
    line.box.set_margin_start(16 * v.depth);
    line.arrow.set_from_icon_name(v.open ? "pan-down-symbolic" : "pan-end-symbolic");
    line.arrow.set_opacity(v.opens ? 1.0 : 0.0);
    line.away.set_visible(v.kind == Kind::Watch && v.depth == 0);
    line.name.set_text(v.kind == Kind::More ? "Show more" : text_of(v.name));
    line.name.set_css_classes(v.kind == Kind::More ? std::vector<Glib::ustring>{"dim"} : std::vector<Glib::ustring>{"name"});
    const auto value = v.kind == Kind::Late ? "not reached yet" : text_of(v.value);
    line.value.set_text(value);
    line.value.set_css_classes(v.wrong || v.kind == Kind::Late ? std::vector<Glib::ustring>{"value", "dim"}
                               : v.changed ? std::vector<Glib::ustring>{"value", "changed"} : std::vector<Glib::ustring>{"value"});
    std::string tip = v.kind == Kind::More ? "" : text_of(v.name) + (v.type.empty() ? "" : "\n" + text_of(v.type)) + (value.empty() ? "" : "\n" + value);
    if (!m_popover.get_visible()) line.box.set_tooltip_text(tip);
}

void VarsPane::show(const std::vector<Var>& rows) {
    // Only what is not the same is taken out and put in: the rest stays under the eye.
    const guint had = m_items->get_n_items(), n = static_cast<guint>(rows.size());
    guint top = 0, end = 0;
    while (top < had && top < n && same_row(m_items->get_item(top)->var, rows[top])) ++top;
    while (end < had - top && end < n - top && same_row(m_items->get_item(had - 1 - end)->var, rows[n - 1 - end])) ++end;
    for (guint i = 0; i < top; ++i) m_items->get_item(i)->var = rows[i];
    for (guint i = 0; i < end; ++i) m_items->get_item(had - 1 - i)->var = rows[n - 1 - i];
    if (top + end < had || top + end < n) {
        std::vector<Glib::RefPtr<Item>> fresh;
        for (guint i = top; i < n - end; ++i) fresh.push_back(Item::create(rows[i]));
        m_items->splice(top, had - end - top, fresh);
    }
    for (const auto& [_, line] : m_lines) if (line->item) paint(*line);
    if (m_added.empty()) return;
    for (guint i = 0; i < n; ++i)
        if (rows[i].kind == Kind::Watch && rows[i].depth == 0 && rows[i].name == m_added) {
            m_added.clear();
            gtk_list_view_scroll_to(m_list.gobj(), i, GTK_LIST_SCROLL_NONE, nullptr);
            return;
        }
}

Glib::RefPtr<VarsPane::Item> VarsPane::chosen() const {
    const auto at = m_selection->get_selected();
    return at < m_items->get_n_items() ? m_items->get_item(at) : Glib::RefPtr<Item>{};
}

void VarsPane::focus_chosen() {
    if (const auto at = m_selection->get_selected(); at < m_items->get_n_items())
        gtk_list_view_scroll_to(m_list.gobj(), at, GTK_LIST_SCROLL_FOCUS, nullptr);
    m_list.grab_focus();
}

void VarsPane::press(guint at) {
    const auto v = m_items->get_item(at)->var;   // a copy: the answer may come at once
    if (v.kind == Kind::More) { if (on_more) on_more(v.path); }
    else if (v.opens && on_open) on_open(v.path, !v.open);
}

bool VarsPane::key(guint k, Gdk::ModifierType state) {
    const auto held = state & (Gdk::ModifierType::CONTROL_MASK | Gdk::ModifierType::SHIFT_MASK | Gdk::ModifierType::ALT_MASK);
    const auto item = chosen();
    if (!item) return false;
    const auto v = item->var;
    if (held == Gdk::ModifierType::CONTROL_MASK && gdk_keyval_to_lower(k) == GDK_KEY_c) { copy(item); return true; }
    if (held != Gdk::ModifierType{}) return false;
    switch (k) {
        case GDK_KEY_Return: case GDK_KEY_KP_Enter: case GDK_KEY_space:
            press(m_selection->get_selected());
            return true;
        case GDK_KEY_Right:
            if (v.opens && !v.open && on_open) on_open(v.path, true);
            return true;
        case GDK_KEY_Left:
            if (v.open) { if (on_open) on_open(v.path, false); return true; }
            for (guint at = m_selection->get_selected(); at-- > 0;)   // to the one it is in
                if (m_items->get_item(at)->var.depth < v.depth) {
                    gtk_list_view_scroll_to(m_list.gobj(), at, static_cast<GtkListScrollFlags>(GTK_LIST_SCROLL_SELECT | GTK_LIST_SCROLL_FOCUS), nullptr);
                    break;
                }
            return true;
        case GDK_KEY_Delete: case GDK_KEY_KP_Delete:
            if (v.kind == Kind::Watch && v.depth == 0 && on_unwatch) on_unwatch(v.name);
            return true;
        default: return false;
    }
}

void VarsPane::menu_at(Line& line, double x, double y) {
    if (!line.item || line.item->var.kind == Kind::More) return;
    const auto [found, at] = m_items->find(line.item);
    if (!found) return;
    gtk_list_view_scroll_to(m_list.gobj(), at, static_cast<GtkListScrollFlags>(GTK_LIST_SCROLL_SELECT | GTK_LIST_SCROLL_FOCUS), nullptr);
    const auto& v = line.item->var;
    m_menu->remove_all();
    if (!v.value.empty() && !v.wrong) m_menu->append("Copy Value", "vars.copy");
    if (v.depth == 0 && v.kind == Kind::Watch) m_menu->append("Don't Watch", "vars.unwatch");
    else if (v.depth == 0 && (v.kind == Kind::Here || v.kind == Kind::Late) && v.path == v.name && v.name.find(' ') == std::string::npos) m_menu->append("Watch", "vars.watch");
    if (m_menu->get_n_items() == 0) return;
    double px = 0, py = 0;
    if (!line.box.translate_coordinates(*this, x, y, px, py)) return;
    m_popover.set_pointing_to({static_cast<int>(px), static_cast<int>(py), 1, 1});
    for (const auto& [_, l] : m_lines) l->box.set_has_tooltip(false);   // they would come up over the menu
    m_popover.popup();
}

void VarsPane::copy(const Glib::RefPtr<Item>& item) {
    if (item && !item->var.value.empty()) get_clipboard()->set_text(text_of(item->var.value));
}

}  // namespace naomi
