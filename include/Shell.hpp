#pragma once
#include "EditorPane.hpp"
#include "WelcomePage.hpp"
#include "core/Document.hpp"
#include "core/OpenTarget.hpp"
#include "core/TextFile.hpp"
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
//   helper    src/Shell_helpers.cpp   what handlers share: open, save, ask, paint
//   glue      src/Shell.cpp           the ctor and the order of build_ui()
//
// Finding things
//   "What happens to `naomi FILE:LINE`?"   App.cpp, then open_from_outside
//   "What asks before losing work?"        confirm_discard
//   "What asks when the disk changed?"     save_to
//   "Where is a file read or written?"     core/TextFile, nowhere else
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
    void build_body();                                           // zone: welcome | editor, over the status line
    Glib::RefPtr<Gio::Menu> build_menu();                        // zone

    // ── bindings ───────────────────────────────────────────────────────────
    void bind_actions();                                         // bindings
    void bind_editor();                                          // bindings: the pane's callbacks

    // ── handlers ───────────────────────────────────────────────────────────
    void on_new();                                               // handler
    void on_open();                                              // handler
    void on_save();                                              // handler: Save As if it has no file yet
    void on_save_as();                                           // handler
    void on_close();                                             // handler: the file goes, the window stays
    bool on_close_request() override;                            // handler: the window's X, and Quit
    void on_recent_open(const std::string& path);                // handler
    void on_recent_clear();                                      // handler
    void on_shortcuts();                                         // handler
    void on_about();                                             // handler

    // ── helpers ────────────────────────────────────────────────────────────
    void open_target(const core::OpenTarget& t);                 // helper: ask about unsaved work, then open
    bool open_document(const std::string& path);                 // helper: read it, show it, note it
    void save_to(const std::string& path, Then then, bool overwrite = false);   // helper: `then` only if saved
    void save_as_then(Then then);                                // helper
    void confirm_discard(Then then);                             // helper: "Save changes?"
    // helper: `answer` gets the button's index; Esc is button 0, always Cancel.
    void ask(const std::string& heading, const std::string& detail,
             const std::vector<Glib::ustring>& buttons, std::function<void(int)> answer);
    void show_error(const std::string& heading, const std::string& detail);     // helper
    void dialog_done();                                          // helper: open what arrived meanwhile
    void set_closed(bool closed);                                // helper: the welcome page, greyed commands
    void say(const std::string& message);                        // helper: the status line, for a while
    void update_title();                                         // helper
    void update_status();                                        // helper
    void update_undo();                                          // helper
    void note_recent(const std::string& path);                   // helper
    void paint_recents();                                        // helper: the submenu and the welcome page
    std::string recents_file() const;                            // helper

    widgets::Button     m_open_button;
    widgets::Button     m_save_button;
    widgets::MenuButton m_menu_button;

    widgets::Box        m_body;
    widgets::Stack      m_stack;        // "welcome" | "editor"
    WelcomePage         m_welcome;
    EditorPane          m_editor;
    widgets::Box        m_status;
    widgets::Label      m_status_left;  // the path, or what say() said
    widgets::Label      m_status_right; // caret, language, encoding, line endings

    // The open file. m_format and m_stamp came with it from core/TextFile and
    // go back with it on save.
    core::DocState      m_doc;
    core::Format        m_format;
    core::Stamp         m_stamp;

    bool                m_quitting = false;   // already asked: really close now
    int                 m_dialogs = 0;        // open dialogs of ours
    core::OpenTarget    m_waiting;            // a file that arrived while one was open
    sigc::connection    m_say_timer;
    std::string         m_said;

    std::vector<std::string>        m_recents;
    Glib::RefPtr<Gio::Menu>         m_recents_menu;
    Glib::RefPtr<Gio::SimpleAction> m_recents_clear, m_act_undo, m_act_redo;

    std::unique_ptr<AboutWindow>     m_about;       // built once, hidden on close
    std::unique_ptr<ShortcutsDialog> m_shortcuts;   // the same
};

}  // namespace naomi
