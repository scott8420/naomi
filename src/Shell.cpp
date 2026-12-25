#include "Shell.hpp"
#include "AboutWindow.hpp"      // complete types for the unique_ptrs in ~Shell()
#include "SettingsWindow.hpp"
#include "ShortcutsDialog.hpp"
#include "Trash.hpp"
#include "core/Recents.hpp"

#include <glibmm/main.h>
#include <glibmm/miscutils.h>

// Shell.cpp -- GLUE. The ctor and the order things are built in. Every other
// body lives in its category's file (the index is in Shell.hpp).

namespace naomi {

namespace {
WelcomePage::Texts welcome_texts() {
    WelcomePage::Texts t;
    t.heading  = "Naomi";
    t.line     = "Start a new file, or open a file or a folder.";
    t.recent   = "Recent";
    return t;
}
}  // namespace

Shell::Shell()
    : m_about_button("shell.about_button"),
      m_tree_button("shell.tree_button"),
      m_open_button("shell.open"),
      m_save_button("shell.save"),
      m_preview_button("shell.preview_button"),
      m_build_button("shell.build_button"),
      m_terminal_button("shell.terminal_button"),
      m_info_button("shell.info_button"),
      m_menu_button("shell.menu_button"),
      m_body("shell.body", Gtk::Orientation::VERTICAL),
      m_overlay("shell.overlay"),
      m_across("shell.across", Gtk::Orientation::HORIZONTAL),
      m_info("shell.info"),
      m_paned("shell.paned", Gtk::Orientation::HORIZONTAL),
      m_tree("shell.tree"),
      m_quick("shell.quick"),
      m_stack("shell.stack"),
      m_split("shell.split", Gtk::Orientation::VERTICAL),
      m_pair("shell.pair", Gtk::Orientation::HORIZONTAL),
      m_preview("shell.preview"),
      m_welcome("shell.welcome", welcome_texts()),
      m_text_side("shell.text_side", Gtk::Orientation::VERTICAL),
      m_strip("shell.tabs"),
      m_find("shell.find"),
      m_go("shell.go"),
      m_rename("shell.rename"),
      m_language_box("shell.language"),
      m_below("shell.below"),
      m_search("shell.search"),
      m_build("shell.build"),
      m_debug_pane("shell.debug"),
      m_terminal("shell.terminal"),
      m_status("shell.status", Gtk::Orientation::HORIZONTAL, 16),
      m_status_left("shell.status.left"),
      m_status_branch("shell.status.branch"),
      m_status_help("shell.status.help"),
      m_status_place("shell.status.place"),
      m_status_language("shell.status.language"),
      m_status_right("shell.status.right"),
      m_files(to_trash),
      m_rooms(Glib::build_filename(std::string(g_get_user_state_dir()), "naomi", "unsaved")),
      m_keeper([this](const std::string& why) {
          {
              const std::lock_guard hold(m_kept_lock);
              m_kept_why = why;
          }
          m_kept_news.emit();
      }),
      m_palettes(Glib::build_filename(Glib::get_user_config_dir(), "naomi", "palettes")) {
    set_name("shell.window");
    add_css_class("look");
}

Shell::~Shell() {
    for (const auto& t : m_tabs) t->format_run.stop();
    m_debug_calm.disconnect();
    m_dap.reset();   // its thread may be about to call
}

void Shell::build_ui() {
    build_header();
    build_body();
    bind_actions();
    bind_strip();
    bind_folder();
    bind_edit();
    bind_find();
    bind_build();
    bind_debug();
    bind_terminal();
    bind_git();
    bind_help();
    bind_names();
    bind_info();
    bind_format();
    bind_preview();
    bind_disk();
    bind_choices();
    bind_palettes();
    m_recents = core::load_recents(recents_file());
    paint_recents();
    m_languages.load(languages_file());
    m_plan.load(debug_file());
    load_settings();   // before the tabs: they are born wearing the palette
    load_session();
    find_project();
    Glib::signal_idle().connect_once([this] { offer_unsaved(); });   // a question needs its window up
}

}  // namespace naomi
