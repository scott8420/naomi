#pragma once
#include "core/Dap.hpp"
#include "widgets/Widgets.hpp"

#include <giomm/liststore.h>
#include <giomm/menu.h>
#include <gtkmm/listview.h>
#include <gtkmm/popovermenu.h>
#include <gtkmm/singleselection.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// VarsPane -- in the debugger's panel: the watch list, and under it the variables of
// the call that is looked at.
//
// It shows rows and keeps none of what they mean: opening one, or watching something,
// is a callback, and new rows come back.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class VarsPane : public widgets::Box {
public:
    explicit VarsPane(std::string_view name);
    ~VarsPane() override;

    // A row that was there before stays the same row: chosen, and where it was.
    void show(const std::vector<core::Dap::Var>& rows);

    std::function<void(const std::string& what)> on_watch;
    std::function<void(const std::string& what)> on_unwatch;
    std::function<void(const std::string& path, bool open)> on_open;
    std::function<void(const std::string& path)> on_more;     // more of what is in it
    std::function<void()> on_closed;

private:
    class Item;
    struct Line;                               // one recycled row widget

    void build_list();
    void paint(Line& line);
    void press(guint at);
    bool key(guint key, Gdk::ModifierType state);
    void focus_chosen();
    void menu_at(Line& line, double x, double y);
    Glib::RefPtr<Item> chosen() const;
    void copy(const Glib::RefPtr<Item>& item);

    widgets::Entry          m_new;
    widgets::ScrolledWindow m_scroller;
    Gtk::ListView           m_list;
    Glib::RefPtr<Gio::ListStore<Item>> m_items;
    Glib::RefPtr<Gtk::SingleSelection> m_selection;
    std::map<Gtk::Widget*, Line*>      m_lines;
    std::string             m_added;           // a watch typed just now: to be seen when it comes
    Glib::RefPtr<Gio::Menu> m_menu = Gio::Menu::create();
    Gtk::PopoverMenu        m_popover;
    sigc::connection        m_back;            // of the keyboard, after the menu
};

}  // namespace naomi
