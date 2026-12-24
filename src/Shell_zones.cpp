#include "Shell.hpp"

#include <gtkmm/headerbar.h>

// Shell_zones.cpp -- ZONES. Building the window's named regions.

namespace naomi {

void Shell::build_header() {  // zone
    auto header = Gtk::make_managed<Gtk::HeaderBar>();

    m_tree_button.set_icon_name("sidebar-show-symbolic");
    m_tree_button.set_action_name("win.show-tree");
    m_tree_button.set_tooltip_text("Show or hide the folder (F9)");
    header->pack_start(m_tree_button);

    m_open_button.set_label("Open…");
    m_open_button.set_action_name("win.open");
    m_open_button.set_tooltip_text("Open a file (Ctrl+O)");
    header->pack_start(m_open_button);

    m_menu_button.set_icon_name("open-menu-symbolic");
    m_menu_button.set_menu_model(build_menu());
    m_menu_button.set_tooltip_text("Menu (F10)");
    m_menu_button.set_primary(true);
    header->pack_end(m_menu_button);

    m_info_button.set_icon_name("dialog-information-symbolic");
    m_info_button.set_action_name("win.show-info");
    m_info_button.set_tooltip_text("Show or hide the info about the selected file (Shift+F9)");
    header->pack_end(m_info_button);

    m_preview_button.set_icon_name("sidebar-show-right-symbolic");
    m_preview_button.set_action_name("win.show-preview");
    m_preview_button.set_tooltip_text("Show or hide the preview (Ctrl+Shift+V)");
    header->pack_end(m_preview_button);

    m_build_button.set_icon_name("system-run-symbolic");
    m_build_button.set_action_name("win.show-build");
    m_build_button.set_tooltip_text("Show or hide the build panel (Ctrl+Shift+M)");
    m_build_button.set_visible(false);
    header->pack_end(m_build_button);

    m_terminal_button.set_icon_name("utilities-terminal-symbolic");
    m_terminal_button.set_tooltip_text("Show or hide the terminal (Ctrl+`)");
    m_terminal_button.set_focus_on_click(false);
    header->pack_end(m_terminal_button);

    m_save_button.set_label("Save");
    m_save_button.set_action_name("win.save");
    m_save_button.set_tooltip_text("Save (Ctrl+S)");
    header->pack_end(m_save_button);
    set_titlebar(*header);
}

void Shell::build_body() {  // zone: tree | tabs or welcome | preview, over the search, the build or the terminal; the info; the status line
    m_strip.set_scrollable(true);
    m_strip.set_show_border(false);
    m_strip.set_focusable(false);   // Ctrl+Z must stay the text's after a click on a tab
    m_strip.popup_enable();         // right click: the list of them all
    m_stack.set_transition_type(Gtk::StackTransitionType::CROSSFADE);
    m_stack.set_transition_duration(120);
    m_stack.set_vhomogeneous(false);   // or each recent file on the welcome page, unseen, takes height from the panel below
    m_stack.add(m_welcome, "welcome");
    m_strip.set_vexpand(true);
    m_text_side.append(m_strip);
    m_text_side.append(m_find);
    m_text_side.append(m_go);
    m_stack.add(m_text_side, "tabs");
    m_stack.set_hexpand(true);

    m_tree.set_size_request(120, -1);
    m_paned.set_start_child(m_tree);
    m_stack.set_size_request(200, -1);
    m_preview.set_size_request(200, -1);
    m_pair.set_start_child(m_stack);
    m_pair.set_end_child(m_preview);
    m_pair.set_shrink_start_child(false);
    m_pair.set_shrink_end_child(false);
    m_split.set_start_child(m_pair);
    m_below.append(m_search);
    m_below.append(m_build);
    m_below.append(m_terminal);
    m_below.set_visible(false);
    m_search.set_hexpand(true);
    m_build.set_hexpand(true);
    m_terminal.set_hexpand(true);
    m_split.set_end_child(m_below);
    m_split.set_resize_end_child(false);
    m_split.set_shrink_start_child(false);
    m_split.set_shrink_end_child(false);
    m_paned.set_end_child(m_split);
    m_paned.set_resize_start_child(false);   // a wider window is more text, not more tree
    m_paned.set_shrink_start_child(false);
    m_paned.set_shrink_end_child(false);
    m_paned.set_hexpand(true);
    m_across.append(m_paned);
    m_across.append(m_info);
    m_overlay.set_child(m_across);
    m_overlay.add_overlay(m_quick);
    m_overlay.add_overlay(m_language_box);
    m_overlay.set_vexpand(true);
    m_body.append(m_overlay);

    m_status.add_css_class("status-line");
    m_status_left.set_xalign(0.0f);
    m_status_left.set_hexpand(true);
    m_status_left.set_ellipsize(Pango::EllipsizeMode::MIDDLE);
    m_status_branch.set_ellipsize(Pango::EllipsizeMode::MIDDLE);
    m_status_branch.set_max_width_chars(24);
    m_status_place.add_css_class("numeric");
    m_status_right.add_css_class("numeric");
    m_status_language.set_has_frame(false);
    m_status_language.set_focusable(false);   // the keyboard has Ctrl+Shift+L
    m_status_language.set_action_name("win.language");
    m_status_language.set_tooltip_text("Colour this file as another language (Ctrl+Shift+L)");
    m_status.append(m_status_left);
    m_status.append(m_status_branch);
    m_status.append(m_status_place);
    m_status.append(m_status_language);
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
    open->append("Go to File…", "win.quick-open");
    open->append("Reopen Closed Tab", "win.reopen");
    menu->append_section(open);

    auto folder = Gio::Menu::create();
    folder->append("Open Folder…", "win.open-folder");
    folder->append("Close Folder", "win.close-folder");
    folder->append("Show Folder", "win.show-tree");
    folder->append("Show File Info", "win.show-info");
    menu->append_section(folder);

    auto keep = Gio::Menu::create();
    keep->append("Save", "win.save");
    keep->append("Save As…", "win.save-as");
    keep->append("Close Tab", "win.close");
    menu->append_section(keep);

    auto edit = Gio::Menu::create();
    edit->append("Undo", "win.undo");
    edit->append("Redo", "win.redo");
    auto lines = Gio::Menu::create();
    lines->append("Comment or Uncomment", "win.comment");
    lines->append("Duplicate Below", "win.duplicate-down");
    lines->append("Duplicate Above", "win.duplicate-up");
    edit->append_submenu("Lines", lines);
    menu->append_section(edit);
    m_choice_menu = Gio::Menu::create();   // "Undo Rename ...", when there is one
    menu->append_section(m_choice_menu);

    auto find = Gio::Menu::create();
    find->append("Find…", "win.find");
    find->append("Replace…", "win.replace");
    find->append("Go to Line…", "win.go-to-line");
    find->append("Find in Folder…", "win.search");
    find->append("Replace in Folder…", "win.search-replace");
    menu->append_section(find);

    auto project = Gio::Menu::create();
    auto jobs = Gio::Menu::create();
    jobs->append("Build", "win.build");
    jobs->append("Selftest", "win.selftest");
    jobs->append("Install", "win.install");
    jobs->append("Stop", "win.build-stop");
    jobs->append("Next Error", "win.next-problem");
    jobs->append("Previous Error", "win.prev-problem");
    jobs->append("Show or Hide the Panel", "win.show-build");
    project->append_submenu("Build", jobs);
    project->append("Terminal", "win.terminal");
    auto docs = Gio::Menu::create();
    for (const auto& p : core::papers()) docs->append(p.title, "win.paper-" + p.id);
    project->append_submenu("Project Docs", docs);
    project->append("Compare with Last Commit", "win.compare");
    menu->append_section(project);

    auto format = Gio::Menu::create();
    format->append("Format", "win.format");
    auto on_save = Gio::Menu::create();
    for (const auto& f : core::formatters())
        on_save->append(f.title + (f.id == "cpp" ? " (With a .clang-format)" : ""), "win.format-on-save-" + f.id);
    format->append_submenu("Format on Save", on_save);
    menu->append_section(format);

    auto preview = Gio::Menu::create();
    preview->append("Show Preview", "win.show-preview");
    preview->append("Scripts and Web in Preview", "win.preview-web");
    menu->append_section(preview);

    auto look = Gio::Menu::create();
    m_palette_menu = Gio::Menu::create();
    look->append_submenu("Palette", m_palette_menu);
    auto zoom = Gio::Menu::create();
    zoom->append("Bigger", "win.zoom-in");
    zoom->append("Smaller", "win.zoom-out");
    zoom->append("Its Own Size", "win.zoom-reset");
    look->append_submenu("Zoom", zoom);
    look->append("Language…", "win.language");
    menu->append_section(look);

    auto app = Gio::Menu::create();
    app->append("Settings", "win.settings");
    app->append("Keyboard Shortcuts", "win.shortcuts");
    app->append("About Naomi", "win.about");
    app->append("Quit", "win.quit");
    menu->append_section(app);
    return menu;
}

}  // namespace naomi
