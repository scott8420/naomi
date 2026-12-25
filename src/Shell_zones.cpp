#include "Shell.hpp"

#include <gtkmm/headerbar.h>

// Shell_zones.cpp -- ZONES. Building the window's named regions.

namespace naomi {

void Shell::build_header() {  // zone
    auto header = Gtk::make_managed<Gtk::HeaderBar>();

    m_about_button.set_icon_name("naomi-logo-symbolic");
    m_about_button.set_action_name("win.about");
    m_about_button.set_tooltip_text("About Naomi (F1)");
    m_about_button.set_focus_on_click(false);
    header->pack_start(m_about_button);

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

void Shell::build_body() {  // zone: tree | tabs or welcome | preview, over the search, the build, the debugger or the terminal; the info; the status line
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
    m_text_side.append(m_rename);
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
    m_below.append(m_debug_pane);
    m_below.append(m_terminal);
    m_below.set_visible(false);
    m_search.set_hexpand(true);
    m_build.set_hexpand(true);
    m_debug_pane.set_hexpand(true);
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
    m_status_help.set_has_frame(false);
    m_status_help.set_focusable(false);   // the keyboard has Ctrl+F8
    m_status_help.set_visible(false);
    m_status_place.add_css_class("numeric");
    m_status_right.add_css_class("numeric");
    m_status_language.set_has_frame(false);
    m_status_language.set_focusable(false);   // the keyboard has Ctrl+Shift+L
    m_status_language.set_action_name("win.language");
    m_status_language.set_tooltip_text("Colour this file as another language (Ctrl+Shift+L)");
    m_status.append(m_status_left);
    m_status.append(m_status_branch);
    m_status.append(m_status_help);
    m_status.append(m_status_place);
    m_status.append(m_status_language);
    m_status.append(m_status_right);
    m_body.append(m_status);
    set_child(m_body);
}

// The top level is one row for each kind of thing, so it never scrolls. A new
// verb goes in one of these submenus, not beside them.
Glib::RefPtr<Gio::Menu> Shell::build_menu() {  // zone
    auto menu = Gio::Menu::create();
    auto kinds = Gio::Menu::create();
    kinds->append_submenu("File", build_file_menu());
    kinds->append_submenu("Edit", build_edit_menu());
    kinds->append_submenu("Find", build_find_menu());
    kinds->append_submenu("View", build_view_menu());
    kinds->append_submenu("Project", build_project_menu());
    kinds->append_submenu("Build", build_jobs_menu());
    kinds->append_submenu("Debug", build_debug_menu());
    menu->append_section(kinds);

    auto app = Gio::Menu::create();
    app->append("Settings", "win.settings");
    app->append("Keyboard Shortcuts", "win.shortcuts");
    app->append("About Naomi", "win.about");
    app->append("Quit", "win.quit");
    menu->append_section(app);
    return menu;
}

Glib::RefPtr<Gio::Menu> Shell::build_file_menu() {  // zone
    auto menu = Gio::Menu::create();
    auto open = Gio::Menu::create();
    open->append("New", "win.new");
    open->append("Open…", "win.open");
    m_recents_menu = Gio::Menu::create();
    open->append_submenu("Open Recent", m_recents_menu);
    open->append("Reopen Closed Tab", "win.reopen");
    menu->append_section(open);
    auto keep = Gio::Menu::create();
    keep->append("Save", "win.save");
    keep->append("Save As…", "win.save-as");
    menu->append_section(keep);
    auto close = Gio::Menu::create();
    close->append("Close Tab", "win.close");
    menu->append_section(close);
    return menu;
}

namespace {
// A key that isn't an accelerator, beside its row all the same.
Glib::RefPtr<Gio::MenuItem> key_shown(const Glib::ustring& label, const Glib::ustring& action, const Glib::ustring& key) {
    auto item = Gio::MenuItem::create(label, action);
    item->set_attribute_value("accel", Glib::Variant<Glib::ustring>::create(key));
    return item;
}
}  // namespace

Glib::RefPtr<Gio::Menu> Shell::build_names_menu() {  // zone
    auto menu = Gio::Menu::create();
    auto name = Gio::Menu::create();
    name->append("Go to Definition", "win.definition");
    name->append("Find Uses", "win.uses");
    name->append_item(key_shown("Rename in the Code…", "win.rename-name", "F2"));
    name->append("What Is This?", "win.explain");
    menu->append_section(name);
    auto debug = Gio::Menu::create();
    debug->append("Toggle Breakpoint", "win.breakpoint");
    debug->append("Watch", "win.watch");
    menu->append_section(debug);
    return menu;
}

Glib::RefPtr<Gio::Menu> Shell::build_edit_menu() {  // zone
    auto menu = Gio::Menu::create();
    auto undo = Gio::Menu::create();
    undo->append("Undo", "win.undo");
    undo->append("Redo", "win.redo");
    menu->append_section(undo);
    m_choice_menu = Gio::Menu::create();   // "Undo Rename ...", when there is one
    menu->append_section(m_choice_menu);
    auto lines = Gio::Menu::create();
    lines->append("Suggest a Name", "win.complete");
    lines->append("Comment or Uncomment", "win.comment");
    lines->append("Duplicate Below", "win.duplicate-down");
    lines->append("Duplicate Above", "win.duplicate-up");
    menu->append_section(lines);
    auto format = Gio::Menu::create();
    format->append_item(key_shown("Rename in the Code…", "win.rename-name", "F2"));
    format->append("Format", "win.format");
    auto on_save = Gio::Menu::create();
    for (const auto& f : core::formatters())
        on_save->append(f.title + (f.id == "cpp" ? " (With a .clang-format)" : ""), "win.format-on-save-" + f.id);
    format->append_submenu("Format on Save", on_save);
    format->append("Language…", "win.language");
    menu->append_section(format);
    return menu;
}

Glib::RefPtr<Gio::Menu> Shell::build_find_menu() {  // zone
    auto menu = Gio::Menu::create();
    auto here = Gio::Menu::create();
    here->append("Find…", "win.find");
    here->append("Replace…", "win.replace");
    menu->append_section(here);
    auto folder = Gio::Menu::create();
    folder->append("Find in Folder…", "win.search");
    folder->append("Replace in Folder…", "win.search-replace");
    menu->append_section(folder);
    auto go = Gio::Menu::create();
    go->append("Go to File…", "win.quick-open");
    go->append("Go to Line…", "win.go-to-line");
    go->append("Back", "win.go-back");
    go->append("Forward", "win.go-forward");
    menu->append_section(go);
    auto name = Gio::Menu::create();
    name->append("Go to Definition", "win.definition");
    name->append("Find Uses", "win.uses");
    name->append("What Is This?", "win.explain");
    menu->append_section(name);
    return menu;
}

Glib::RefPtr<Gio::Menu> Shell::build_view_menu() {  // zone
    auto menu = Gio::Menu::create();
    auto panels = Gio::Menu::create();
    panels->append("Folder", "win.show-tree");
    panels->append("File Info", "win.show-info");
    panels->append("Preview", "win.show-preview");
    panels->append("Build Panel", "win.show-build");
    panels->append("Debug Panel", "win.show-debug");
    panels->append("Terminal", "win.terminal");
    menu->append_section(panels);
    auto preview = Gio::Menu::create();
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
    look->append("Wrap Long Lines", "win.wrap");
    menu->append_section(look);
    return menu;
}

Glib::RefPtr<Gio::Menu> Shell::build_project_menu() {  // zone
    auto menu = Gio::Menu::create();
    auto file = Gio::Menu::create();
    file->append("New Project…", "win.new-project");
    file->append("Open Project…", "win.open-project");
    file->append("Save Project", "win.save-project");
    file->append("Close Project", "win.close-project");
    menu->append_section(file);
    auto folder = Gio::Menu::create();
    folder->append("Open Folder…", "win.open-folder");
    folder->append("Close Folder", "win.close-folder");
    menu->append_section(folder);
    auto docs = Gio::Menu::create();
    for (const auto& p : core::papers()) docs->append(p.title, "win.paper-" + p.id);
    menu->append_section("Docs", docs);
    auto git = Gio::Menu::create();
    git->append("Compare with Last Commit", "win.compare");
    menu->append_section(git);
    return menu;
}

Glib::RefPtr<Gio::Menu> Shell::build_jobs_menu() {  // zone
    auto menu = Gio::Menu::create();
    auto jobs = Gio::Menu::create();
    jobs->append("Build", "win.build");
    jobs->append("Selftest", "win.selftest");
    jobs->append("Install", "win.install");
    jobs->append("Stop", "win.build-stop");
    menu->append_section(jobs);
    auto errors = Gio::Menu::create();
    errors->append("Next Error", "win.next-problem");
    errors->append("Previous Error", "win.prev-problem");
    menu->append_section(errors);
    auto typing = Gio::Menu::create();
    typing->append("Mark Errors While Typing", "win.check-typing");
    typing->append("Next in This File", "win.next-fault");
    typing->append("Previous in This File", "win.prev-fault");
    menu->append_section(typing);
    return menu;
}

Glib::RefPtr<Gio::Menu> Shell::build_debug_menu() {  // zone
    auto menu = Gio::Menu::create();
    auto run = Gio::Menu::create();
    run->append("Start or Continue", "win.debug");
    run->append("Pause", "win.debug-pause");
    run->append("Stop", "win.debug-stop");
    menu->append_section(run);
    auto step = Gio::Menu::create();
    step->append("Step Over", "win.debug-over");
    step->append("Step Into", "win.debug-into");
    step->append("Step Out", "win.debug-out");
    menu->append_section(step);
    auto stops = Gio::Menu::create();
    stops->append("Toggle Breakpoint", "win.breakpoint");
    stops->append("Remove All Breakpoints", "win.no-breakpoints");
    stops->append("Watch Name at Caret", "win.watch");
    menu->append_section(stops);
    auto panel = Gio::Menu::create();
    panel->append("Debug Panel", "win.show-debug");
    menu->append_section(panel);
    return menu;
}

}  // namespace naomi
