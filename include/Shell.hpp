#pragma once
#include "FolderPane.hpp"
#include "Palettes.hpp"
#include "QuickOpenBox.hpp"
#include "Tab.hpp"
#include "WelcomePage.hpp"
#include "core/Choices.hpp"
#include "core/OpenTarget.hpp"
#include "core/Session.hpp"
#include "widgets/Widgets.hpp"

#include <giomm/menu.h>
#include <giomm/simpleaction.h>
#include <gtkmm/applicationwindow.h>
#include <gtkmm/filedialog.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// Shell -- the app window. One class in several files, split by CATEGORY
// (CANON: "the header is the index"). Every method's tag names its file:
//
//   zone      src/Shell_zones.cpp     building the named regions and the menu
//   bindings  src/Shell_bindings.cpp  what is wired to what
//   handler   src/Shell_handlers.cpp  what a user action does (on_*)
//   file      src/Shell_files.cpp     opening, saving, asking
//   tab       src/Shell_tabs.cpp      the tab strip, and the session
//   folder    src/Shell_folder.cpp    the tree's verbs, quick open
//   helper    src/Shell_helpers.cpp   painting: title, status, menus
//   glue      src/Shell.cpp           the ctor and the order of build_ui()
//
// Finding things
//   "What happens to `naomi FILE:LINE`?"   App.cpp, then open_from_outside
//   "What asks before losing work?"        confirm_close, save_all_then
//   "What asks when the disk changed?"     save_to
//   "What happens when a palette is saved?"  Palettes, then bind_palettes
//   "Where is a file read or written?"     core/TextFile, nowhere else
//   "Where is one renamed or trashed?"     core/Files, through core/Choices
//   "What follows a renamed file?"         on_file_moved
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class AboutWindow;
class ShortcutsDialog;

class Shell : public Gtk::ApplicationWindow {
public:
    Shell();
    ~Shell() override;

    void build_ui();                                             // glue

    // From the command line or the file manager, this Naomi's or a second one's.
    void open_from_outside(const std::vector<std::string>& args);   // handler

private:
    using Then = std::function<void()>;

    // ── zones ──────────────────────────────────────────────────────────────
    void build_header();                                         // zone
    void build_body();                                           // zone: tree | tabs or welcome, over the status line
    Glib::RefPtr<Gio::Menu> build_menu();                        // zone

    // ── bindings ───────────────────────────────────────────────────────────
    void bind_actions();                                         // bindings
    void bind_tab(const TabPtr& tab);                            // bindings: one tab's callbacks
    void bind_strip();                                           // bindings: switching and dragging tabs
    void bind_folder();                                          // bindings: the tree and quick open
    void bind_choices();                                         // bindings: the journal, what follows a choice, Ctrl+Z
    void bind_palettes();                                        // bindings: the choice and the file watch

    // ── handlers ───────────────────────────────────────────────────────────
    void on_new();                                               // handler
    void on_open();                                              // handler
    void on_save();                                              // handler: Save As if it has no file yet
    void on_save_as();                                           // handler
    bool on_close_request() override;                            // handler: the window's X, and Quit
    void on_recent_open(const std::string& path);                // handler
    void on_recent_clear();                                      // handler
    void on_palette(const std::string& id);                      // handler: chosen in the menu
    void on_edit_palette();                                      // handler: a shipped one is copied first
    void on_undo_choice(bool redo);                              // handler
    void on_shortcuts();                                         // handler
    void on_about();                                             // handler

    // ── files ──────────────────────────────────────────────────────────────
    void open_target(const core::OpenTarget& t);                 // file: a folder, an open tab, or a new one
    TabPtr open_document(const std::string& path);               // file: into a tab of its own; null if it can't be
    bool read_into(Tab& tab, const std::string& path, std::string& note, std::string& why);   // file
    void save_to(const TabPtr& tab, const std::string& path, Then then, bool overwrite = false);   // file: `then` only if saved
    void save_as_then(const TabPtr& tab, Then then);             // file
    void save_all_then(Then then);                               // file: each unsaved one in turn; stops at the first that isn't
    void confirm_close(const TabPtr& tab, Then then);            // file: "Save changes?"
    // file: `answer` gets the button's index; Esc is button 0, always Cancel.
    void ask(const std::string& heading, const std::string& detail,
             const std::vector<Glib::ustring>& buttons, std::function<void(int)> answer);
    void show_error(const std::string& heading, const std::string& detail);     // file
    void dialog_done();                                          // file: open what arrived meanwhile

    // ── tabs ───────────────────────────────────────────────────────────────
    TabPtr add_tab(TabPtr tab = nullptr);                        // tab: an empty one if not given; after the current one
    void drop_tab(const TabPtr& tab);                            // tab: gone, no questions; kept for Reopen
    void on_close_tab(const TabPtr& tab);                        // tab: asks first
    void on_reopen();                                            // tab: the last one closed
    void on_step_tab(int by);                                    // tab: the next one, round and round
    void show_tab(const TabPtr& tab);                            // tab
    void on_shown(guint page);                                   // tab: the strip switched
    void wake(const TabPtr& tab);                                // tab: read a sleeping one
    TabPtr tab_of(const std::string& path) const;                // tab: null if it isn't open
    TabPtr tab_of(Gtk::Widget* page) const;                      // tab
    std::vector<TabPtr> unsaved() const;                         // tab
    void paint_tabs();                                           // tab: names, dots; the welcome page when there are none
    void focus_text();                                           // tab: or the welcome page
    void load_session();                                         // tab
    void save_session();                                         // tab: now
    void session_changed();                                      // tab: in a moment

    // ── the folder ─────────────────────────────────────────────────────────
    void on_open_folder();                                       // folder
    void on_close_folder();                                      // folder
    void open_folder(const std::string& path);                   // folder
    void show_tree(bool shown);                                  // folder
    void on_focus_tree();                                        // folder
    void on_quick_open();                                        // folder
    void on_file_moved(const std::string& from, const std::string& to);         // folder: tabs and recents follow
    void after_file_verb(bool kept);                             // folder: say what went wrong
    bool show_all() const;                                       // folder: build and .git too

    // ── helpers ────────────────────────────────────────────────────────────
    void say(const std::string& message);                        // helper: the status line, for a while
    void update_title();                                         // helper
    void update_status();                                        // helper
    void update_undo();                                          // helper
    void note_recent(const std::string& path);                   // helper
    void paint_recents();                                        // helper: the submenu and the welcome page
    std::string recents_file() const;                            // helper
    void load_settings();                                        // helper: and wear the chosen palette
    std::string chosen_palette() const;                          // helper: its id
    void paint_palettes();                                       // helper: the submenu
    void paint_choices();                                        // helper: "Undo Rename ..." in the menu
    bool focus_is_text();                                        // helper: a text box has its own Ctrl+Z
    std::string settings_file() const;                           // helper
    std::string session_file() const;                            // helper

    widgets::Button     m_tree_button;
    widgets::Button     m_open_button;
    widgets::Button     m_save_button;
    widgets::MenuButton m_menu_button;

    widgets::Box        m_body;
    widgets::Overlay    m_overlay;      // quick open floats here
    widgets::Paned      m_paned;        // the tree | the stack
    FolderPane          m_tree;
    QuickOpenBox        m_quick;
    widgets::Stack      m_stack;        // "welcome" | "tabs"
    WelcomePage         m_welcome;
    widgets::Notebook   m_strip;
    widgets::Box        m_status;
    widgets::Label      m_status_left;  // the path, or what say() said
    widgets::Label      m_status_right; // caret, language, encoding, line endings

    core::Settings      m_settings;
    core::Files         m_files;
    core::Desk          m_desk{m_settings, m_files};
    core::Choices       m_choices{m_desk};       // everything but typing, which has the text's own undo
    Palettes            m_palettes;
    std::string         m_trouble;               // what is wrong with the palette, until it's mended

    std::vector<TabPtr> m_tabs;                  // as the strip shows them
    TabPtr              m_tab;                   // the one in front; null on the welcome page
    std::vector<core::Session::Tab> m_closed;    // for Reopen, last at the back
    bool                m_restoring = false;     // the session is being put back: nothing is news
    core::Session       m_window;                // its size and the tree's width, as last seen

    bool                m_quitting = false;   // already asked: really close now
    int                 m_dialogs = 0;        // open dialogs of ours
    std::vector<core::OpenTarget> m_waiting;  // files that arrived while one was open
    sigc::connection    m_say_timer, m_session_timer;
    std::string         m_said;

    std::vector<std::string>        m_recents;
    Glib::RefPtr<Gio::Menu>         m_recents_menu;
    Glib::RefPtr<Gio::Menu>         m_palette_menu;
    Glib::RefPtr<Gio::Menu>         m_choice_menu;
    Glib::RefPtr<Gio::SimpleAction> m_recents_clear, m_act_undo, m_act_redo;
    Glib::RefPtr<Gio::SimpleAction> m_act_palette, m_act_undo_choice, m_act_redo_choice;
    Glib::RefPtr<Gio::SimpleAction> m_act_tree, m_act_show_all, m_act_reopen;

    std::unique_ptr<AboutWindow>     m_about;       // built once, hidden on close
    std::unique_ptr<ShortcutsDialog> m_shortcuts;   // the same
};

}  // namespace naomi
