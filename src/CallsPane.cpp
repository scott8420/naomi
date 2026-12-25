#include "CallsPane.hpp"
#include "core/Dap.hpp"

#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/gestureclick.h>
#include <gtkmm/listitem.h>
#include <gtkmm/signallistitemfactory.h>

#include <algorithm>

namespace naomi {

namespace {
Glib::ustring text_of(const std::string& s) {
    char* made = g_utf8_make_valid(s.data(), static_cast<gssize>(s.size()));
    Glib::ustring out(made);
    g_free(made);
    return out;
}
}  // namespace

class CallsPane::Item : public Glib::Object {
public:
    static Glib::RefPtr<Item> create(const Call& c) { return Glib::make_refptr_for_instance(new Item(c)); }
    Call call;
private:
    explicit Item(const Call& c) : call(c) {}
};

struct CallsPane::Line {
    Gtk::Box   box{Gtk::Orientation::HORIZONTAL, 10};
    Gtk::Label name, where;
    Glib::RefPtr<Item> item;
};

CallsPane::CallsPane(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::VERTICAL), m_scroller("shell.debug.calls.scroller") {
    m_items = Gio::ListStore<Item>::create();
    m_selection = Gtk::SingleSelection::create(m_items);
    m_selection->set_autoselect(false);
    m_selection->set_can_unselect(true);

    auto factory = Gtk::SignalListItemFactory::create();
    factory->signal_setup().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        auto* line = new Line;
        line->name.set_hexpand(true);
        line->name.set_xalign(0.0f);
        line->name.set_width_chars(8);
        line->name.set_ellipsize(Pango::EllipsizeMode::START);   // a::long::way::to the function
        line->where.set_ellipsize(Pango::EllipsizeMode::START);
        line->where.add_css_class("where");
        for (auto* l : {&line->name, &line->where}) { l->set_single_line_mode(true); line->box.append(*l); }
        auto click = Gtk::GestureClick::create();
        click->set_button(GDK_BUTTON_PRIMARY);
        click->signal_released().connect([this, line](int n, double, double) {
            if (n != 1 || !line->item) return;   // a double click is one press
            const auto [found, at] = m_items->find(line->item);
            if (found && on_pick) on_pick(static_cast<int>(at));
        });
        line->box.add_controller(click);
        li->set_child(line->box);
        m_lines[&line->box] = line;
    });
    factory->signal_bind().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        const auto it = m_lines.find(li->get_child());
        if (it == m_lines.end()) return;
        auto& line = *it->second;
        line.item = std::dynamic_pointer_cast<Item>(li->get_item());
        const auto& c = line.item->call;
        line.name.set_text(c.name.empty() ? "code without a name" : text_of(core::short_call(c.name)));
        line.name.set_css_classes(c.where.empty() ? std::vector<Glib::ustring>{"dim"} : std::vector<Glib::ustring>{});
        line.where.set_text(text_of(c.where));
        line.where.set_width_chars(std::min(static_cast<int>(c.where.size()), 10));
        line.box.set_tooltip_text(text_of(c.name) + "\n" + (c.path.empty() ? "There is no source for it here" : text_of(c.path)));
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
    m_list.set_name("shell.debug.calls.list");
    m_list.set_model(m_selection);
    m_list.set_factory(factory);
    m_list.signal_activate().connect([this](guint at) { if (on_pick) on_pick(static_cast<int>(at)); });   // Enter; a click is above
    m_scroller.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_scroller.set_vexpand(true);
    m_scroller.set_child(m_list);
    append(m_scroller);

    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect([this](guint k, guint, Gdk::ModifierType) {
        if (k != GDK_KEY_Escape) return false;
        if (on_closed) on_closed();
        return true;
    }, false);
    add_controller(keys);
}

CallsPane::~CallsPane() { m_list.set_factory({}); }

void CallsPane::show(const std::vector<Call>& calls, int at) {
    if (calls != m_calls) {
        // The outer ones are mostly the same after a step.
        std::size_t same = 0;
        while (same < calls.size() && same < m_calls.size() && calls[calls.size() - 1 - same] == m_calls[m_calls.size() - 1 - same]) ++same;
        std::vector<Glib::RefPtr<Item>> fresh;
        for (std::size_t i = 0; i + same < calls.size(); ++i) fresh.push_back(Item::create(calls[i]));
        m_items->splice(0, static_cast<guint>(m_calls.size() - same), fresh);
        m_calls = calls;
    }
    if (at < 0 || at >= static_cast<int>(calls.size())) return;
    if (m_selection->get_selected() != static_cast<guint>(at)) gtk_list_view_scroll_to(m_list.gobj(), static_cast<guint>(at), GTK_LIST_SCROLL_SELECT, nullptr);
}

}  // namespace naomi
