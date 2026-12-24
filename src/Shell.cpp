#include "Shell.hpp"
#include "AboutWindow.hpp"      // complete types for the unique_ptrs in ~Shell()
#include "ShortcutsDialog.hpp"
#include "core/Recents.hpp"

#include <glibmm/miscutils.h>

// Shell.cpp -- GLUE. The ctor and the order things are built in. Every other
// body lives in its category's file (the index is in Shell.hpp).

namespace naomi {

namespace {
WelcomePage::Texts welcome_texts() {
    WelcomePage::Texts t;
    t.heading  = "Naomi";
    t.line     = "Start a new file, or open one.";
    t.recent   = "Recent files";
    return t;
}
}  // namespace

Shell::Shell()
    : m_open_button("shell.open"),
      m_save_button("shell.save"),
      m_menu_button("shell.menu_button"),
      m_body("shell.body", Gtk::Orientation::VERTICAL),
      m_stack("shell.stack"),
      m_welcome("shell.welcome", welcome_texts()),
      m_editor("shell.editor"),
      m_status("shell.status", Gtk::Orientation::HORIZONTAL, 16),
      m_status_left("shell.status.left"),
      m_status_right("shell.status.right"),
      m_palettes(Glib::build_filename(Glib::get_user_config_dir(), "naomi", "palettes")) {
    set_name("shell.window");
    add_css_class("look");
}

Shell::~Shell() = default;

void Shell::build_ui() {
    build_header();
    build_body();
    bind_actions();
    bind_editor();
    bind_palettes();
    m_recents = core::load_recents(recents_file());
    paint_recents();
    set_closed(true);
    load_settings();
    update_undo();
}

}  // namespace naomi
