#include "Shell.hpp"

#include <gtkmm/headerbar.h>

// Shell_zones.cpp -- ZONES. Building the window's named regions.

namespace naomi {

void Shell::build_header() {  // zone
    set_default_size(1000, 720);
    auto header = Gtk::make_managed<Gtk::HeaderBar>();

    m_open_button.set_label("Open…");
    m_open_button.set_action_name("win.open");
    m_open_button.set_tooltip_text("Open a file (Ctrl+O)");
    header->pack_start(m_open_button);

    m_menu_button.set_icon_name("open-menu-symbolic");
    m_menu_button.set_menu_model(build_menu());
    m_menu_button.set_tooltip_text("Menu (F10)");
    m_menu_button.set_primary(true);
    header->pack_end(m_menu_button);

    m_save_button.set_label("Save");
    m_save_button.set_action_name("win.save");
    m_save_button.set_tooltip_text("Save (Ctrl+S)");
    header->pack_end(m_save_button);
    set_titlebar(*header);
}

void Shell::build_body() {  // zone: welcome | editor, over the status line
    m_stack.set_transition_type(Gtk::StackTransitionType::CROSSFADE);
    m_stack.set_transition_duration(120);
    m_stack.add(m_welcome, "welcome");
    m_stack.add(m_editor, "editor");
    m_stack.set_vexpand(true);
    m_body.append(m_stack);

    m_status.add_css_class("status-line");
    m_status_left.set_xalign(0.0f);
    m_status_left.set_hexpand(true);
    m_status_left.set_ellipsize(Pango::EllipsizeMode::MIDDLE);
    m_status_right.add_css_class("numeric");
    m_status.append(m_status_left);
    m_status.append(m_status_right);
    m_body.append(m_status);
    set_child(m_body);
}

Glib::RefPtr<Gio::Menu> Shell::build_menu() {  // zone
    auto menu = Gio::Menu::create();

    auto open = Gio::Menu::create();
    open->append("New", "win.new");
    open->append("Open…", "win.open");
    m_recents_menu = Gio::Menu::create();
    open->append_submenu("Open Recent", m_recents_menu);
    menu->append_section(open);

    auto keep = Gio::Menu::create();
    keep->append("Save", "win.save");
    keep->append("Save As…", "win.save-as");
    keep->append("Close", "win.close");
    menu->append_section(keep);

    auto edit = Gio::Menu::create();
    edit->append("Undo", "win.undo");
    edit->append("Redo", "win.redo");
    menu->append_section(edit);

    auto look = Gio::Menu::create();
    m_palette_menu = Gio::Menu::create();
    look->append_submenu("Palette", m_palette_menu);
    menu->append_section(look);

    auto app = Gio::Menu::create();
    app->append("Keyboard Shortcuts", "win.shortcuts");
    app->append("About Naomi", "win.about");
    app->append("Quit", "win.quit");
    menu->append_section(app);
    return menu;
}

}  // namespace naomi
