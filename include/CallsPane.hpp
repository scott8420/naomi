#pragma once
#include "widgets/Widgets.hpp"

#include <giomm/liststore.h>
#include <gtkmm/listview.h>
#include <gtkmm/singleselection.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// CallsPane -- in the debugger's panel: the call stack, the innermost first. Choosing
// one is a callback.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class CallsPane : public widgets::Box {
public:
    explicit CallsPane(std::string_view name);
    ~CallsPane() override;

    struct Call {
        std::string name;                      // the function
        std::string where;                     // "main.cpp:12"; "": its source isn't here
        std::string path;                      // the whole of it
        bool operator==(const Call&) const = default;
    };
    void show(const std::vector<Call>& calls, int at);   // `at`: the one looked at

    std::function<void(int at)> on_pick;
    std::function<void()> on_closed;

private:
    class Item;
    struct Line;

    widgets::ScrolledWindow m_scroller;
    Gtk::ListView           m_list;
    Glib::RefPtr<Gio::ListStore<Item>> m_items;
    Glib::RefPtr<Gtk::SingleSelection> m_selection;
    std::map<Gtk::Widget*, Line*>      m_lines;
    std::vector<Call>       m_calls;
};

}  // namespace naomi
