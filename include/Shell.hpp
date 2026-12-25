#pragma once
#include "BuildPane.hpp"
#include "DebugPane.hpp"
#include "FindBar.hpp"
#include "FolderPane.hpp"
#include "GitWatch.hpp"
#include "GoBar.hpp"
#include "InfoPane.hpp"
#include "LanguageBox.hpp"
#include "LanguageHelp.hpp"
#include "Palettes.hpp"
#include "PreviewPane.hpp"
#include "QuickOpenBox.hpp"
#include "RenameBar.hpp"
#include "SearchPane.hpp"
#include "Tab.hpp"
#include "TerminalPane.hpp"
#include "WelcomePage.hpp"
#include "core/Choices.hpp"
#include "core/Dap.hpp"
#include "core/DebugPlan.hpp"
#include "core/OpenTarget.hpp"
#include "core/ProjectFile.hpp"
#include "core/Session.hpp"
#include "core/Trail.hpp"
#include "core/Unsaved.hpp"
#include "widgets/Widgets.hpp"

#include <giomm/menu.h>
#include <giomm/simpleaction.h>
#include <glibmm/dispatcher.h>
#include <gtkmm/applicationwindow.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/filedialog.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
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
//   project   src/Shell_project.cpp   name.naomi: new, open, save, close; whose the settings are
//   edit      src/Shell_edit.cpp      comment, duplicate, go to line, the language, .editorconfig, zoom
//   find      src/Shell_find.cpp      the find bar, the search panel, replacing
//   build     src/Shell_build.cpp     the project's scripts, their errors, the space below the text
//   debug     src/Shell_debug.cpp     gdb: starting, stepping, the breakpoints, where the program stands
//   look      src/Shell_look.cpp      in gdb: the call stack, the variables, the watch list
//   terminal  src/Shell_terminal.cpp  your shell below the text, and whose the keys are
//   format    src/Shell_format.cpp    one key, on save, what to install
//   git       src/Shell_git.cpp       what changed since the last commit, the branch
//   compare   src/Shell_compare.cpp   the last commit beside the text, or in Plunk
//   help      src/Shell_help.cpp      errors while typing: which files, the status line, stepping
//   names     src/Shell_names.cpp     what is this, where is it defined and used, renaming it, and the way back
//   info      src/Shell_info.cpp      the panel about the selected file
//   disk      src/Shell_disk.cpp      files changed underneath us; unsaved text kept safe
//   preview   src/Shell_preview.cpp   the page beside the text, and its links
//   helper    src/Shell_helpers.cpp   painting: title, status, menus
//   glue      src/Shell.cpp           the ctor and the order of build_ui()
//
// Finding things
//   "What happens to `naomi FILE:LINE`?"   App.cpp, then open_from_outside
//   "What asks before losing work?"        confirm_close, save_all_then
//   "What asks when the disk changed?"     write_to
//   "What happens when a palette is saved?"  Palettes, then bind_palettes
//   "Where is a file read or written?"     core/TextFile, nowhere else
//   "Where is one renamed or trashed?"     core/Files, through core/Choices
//   "What follows a renamed file?"         on_file_moved
//   "Why is this file indented like that?"  core/EditorConfig, by way of dress
//   "What is a match?"                     core/Search, for the file and the folder
//   "Which tool formats this?"           core/Formatters; run by core/Proc
//   "What makes a folder a project?"       core/Project; the tree shows it: FolderPane
//   "What is in a name.naomi?"             core/ProjectFile
//   "Whose setting is that?"               core/Settings: the open project's, then yours
//   "What does Build run?"                 core/Project; run by BuildPane
//   "What is an error in its output?"      core/BuildLog
//   "What marks an error while I type?"    core/Lsp, kept by LanguageHelp; on_help_news; which program: core/Servers
//   "What offers names while I type?"      EditorPane_offers.cpp; when and which: core/Completion; read by core/Lsp_offers
//   "What does F12 ask, and of whom?"      core/Lsp: Question, Answer; what comes of it: on_answer
//   "What does renaming in the code write?"  on_renamed; core/Lsp_answers trusts no edit; core/Contents writes
//   "What does F5 start?"                  start_debug; the line is core/DebugPlan's; gdb is core/Dap's
//   "How does a breakpoint keep its line?" a mark in EditorPane_stops.cpp, then settle_stops; for gdb: stops_for_gdb
//   "Whose is a key in the terminal?"      core/Terminal: terminal_first
//   "What does git say?"                   core/Git; asked by GitWatch; shown by git_look, mark_lines
//   "Which file is the info about?"        on_selected; what it says: core/FileInfo
//   "What is compared where?"              on_compare: JSON in Plunk, the rest in a ComparePane; its rows: core/Compare
//   "How is Plunk started?"                core/Git: compare_command, from hand_to_plunk
//   "What may a previewed page do?"        PreviewPane; its links: on_preview_link
//   "Another program wrote to an open file?"  check_disk; the rule is core/DiskNews
//   "What survives a crash?"               keep_now, offer_unsaved; the files are core/Unsaved
//   "What writes a replace in the folder?" core/Contents, through core/Choices
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class AboutWindow;
class SettingsWindow;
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
    void build_body();                                           // zone: tree | tabs or welcome | preview, over the search, the build, the debugger or the terminal; the info; the status line
    Glib::RefPtr<Gio::Menu> build_menu();                        // zone
    Glib::RefPtr<Gio::Menu> build_file_menu();                   // zone
    Glib::RefPtr<Gio::Menu> build_edit_menu();                   // zone
    Glib::RefPtr<Gio::Menu> build_names_menu();                  // zone: on a right click in the text
    Glib::RefPtr<Gio::Menu> build_find_menu();                   // zone
    Glib::RefPtr<Gio::Menu> build_view_menu();                   // zone
    Glib::RefPtr<Gio::Menu> build_project_menu();                // zone
    Glib::RefPtr<Gio::Menu> build_jobs_menu();                   // zone
    Glib::RefPtr<Gio::Menu> build_debug_menu();                  // zone

    // ── bindings ───────────────────────────────────────────────────────────
    void bind_actions();                                         // bindings
    void bind_tab(const TabPtr& tab);                            // bindings: one tab's callbacks
    void bind_strip();                                           // bindings: switching and dragging tabs
    void bind_folder();                                          // bindings: the tree and quick open
    void bind_edit();                                            // bindings: the editing keys, their bar and box
    void bind_find();                                            // bindings: the find bar and the search panel
    void bind_build();                                           // bindings: the scripts' keys and their panel
    void bind_debug();                                           // bindings: the keys, the panel's buttons, gdb's news
    void bind_terminal();                                        // bindings: its key, its button, and the keys it needs
    void bind_git();                                             // bindings: what makes the marks look again, and comparing
    void bind_help();                                            // bindings: the servers' news, and the keys to it
    void bind_names();                                           // bindings: the keys for a name in the code, and the way back
    void bind_info();                                            // bindings: the panel, and what selects a file
    void bind_format();                                          // bindings: the key and the switches
    void bind_preview();                                         // bindings: the page and the text, each to the other
    void once_menu_shut(std::function<void()> then);             // bindings
    void bind_disk();                                            // bindings: what looks at the disk again, and being told to stop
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
    void on_settings();                                          // handler
    void on_about();                                             // handler

    // ── files ──────────────────────────────────────────────────────────────
    void open_target(const core::OpenTarget& t);                 // file: a folder, an open tab, or a new one
    TabPtr open_document(const std::string& path);               // file: into a tab of its own; null if it can't be
    bool read_into(Tab& tab, const std::string& path, std::string& note, std::string& why);   // file
    void write_to(const TabPtr& tab, const std::string& path, Then then, bool overwrite,
                  const std::string& said = "Saved");            // file: `then` only if saved. save_to is the way in
    void save_as_then(const TabPtr& tab, Then then);             // file
    void ask_unsaved_then(Then then);                            // file: one question about them all; `then` unless it is Cancel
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
    void load_session(std::string trouble);                      // tab: and what to say when it is back
    int  put_tabs(const std::vector<core::Session::Tab>& tabs, int active, std::vector<std::string>& gone);   // tab: asleep, in an empty strip; which one to show
    std::vector<core::Session::Tab> tabs_now(int& active) const; // tab
    void save_session();                                         // tab: now
    void session_changed();                                      // tab: in a moment

    // ── the folder ─────────────────────────────────────────────────────────
    void on_open_folder();                                       // folder
    void on_close_folder();                                      // folder
    void open_folder(const std::string& path);                   // folder: another project's or none, so the open one is closed first
    void show_folder(const std::string& path, const std::vector<std::string>& expanded = {});   // folder
    void shut_folder();                                          // folder: an empty tree stays
    void show_tree(bool shown);                                  // folder
    void on_focus_tree();                                        // folder
    void on_paper(const core::Paper& paper);                     // folder: HANDOFF, RULES, ARC, rendered
    void on_quick_open();                                        // folder
    void on_file_moved(const std::string& from, const std::string& to);         // folder: tabs and recents follow
    void after_file_verb(bool kept);                             // folder: say what went wrong
    bool show_all() const;                                       // folder: build and .git too

    // ── projects ───────────────────────────────────────────────────────────
    void on_new_project();                                       // project: which folder, then which file
    void on_open_project();                                      // project
    void on_save_project();                                      // project: a folder without one gets one
    void on_close_project();                                     // project
    void open_project(const std::string& file);                  // project: in place of what is open
    void enter_project(const std::string& file, const core::ProjectFile& p);   // project
    void make_project(const std::string& folder);                // project: asks where to keep it
    void leave_then(Then then);                                  // project: all tabs shut, their text asked about; `then` unless it is Cancel
    core::ProjectFile project_now() const;                       // project
    bool save_project(std::string& why);                         // project
    void keep_project();                                         // project: at quitting; a file that is gone stays gone
    void project_saved(const std::string& path);                 // project: it was edited here, as text
    void ask_folder(const std::string& title, const std::string& start, std::function<void(const std::string&)> then);   // project
    void wear_settings();                                        // project: all of them, whoever's they are
    void on_setting(const std::string& id);                      // project: one was chosen, undone or redone
    void paint_project();                                        // project: what can be done, the title

    // ── editing ────────────────────────────────────────────────────────────
    bool in_the_text();                                          // edit: says so if not
    void on_comment();                                           // edit
    void on_duplicate(bool down);                                // edit
    void on_go_to_line();                                        // edit
    void close_go();                                             // edit
    void dress(Tab& tab);                                        // edit: its language, and how its project indents
    void check_rules();                                          // edit
    void on_language();                                          // edit
    void on_language_chosen(const std::optional<std::string>& id, const std::string& title);   // edit
    void language_changed(const std::string& file);              // edit
    std::string language_as(const Tab& tab, const std::string& path) const;     // edit: the id it has, or would under that name
    void language_follows(const Tab& tab, const std::string& path);             // edit: Save As
    std::string languages_file() const;                          // edit
    void save_languages();                                       // edit
    void tidy_for(const TabPtr& tab, const std::string& path);   // edit: what .editorconfig asks of a save
    void on_zoom(int by);                                        // edit
    bool wraps() const;                                          // edit: the switch
    void on_wrap();                                              // edit: Alt+Z
    void wear_wrap();                                            // edit: every tab
    void wear_font();                                            // edit

    // ── finding ────────────────────────────────────────────────────────────
    void on_find(bool replace);                                  // find: Ctrl+F, Ctrl+H
    void close_find();                                           // find
    void mark_tab(bool seek);                                    // find: what the bar looks for, in the tab in front
    void count_found();                                          // find: "3 of 12"
    void on_find_step(int by);                                   // find: F3
    void on_replace(bool all);                                   // find: in this file; the text's own undo
    void on_search(bool replace);                                // find: Ctrl+Shift+F, Ctrl+Shift+H
    void close_search();                                         // find
    SearchPane::Place search_place() const;                      // find
    void on_search_go(const std::string& path, int line, int column, int length);   // find
    void on_replace_in_folder(const std::string& what, const std::string& with, const std::vector<core::FileHits>& files,
                              const core::Finder& finder);       // find: one undo step
    std::optional<core::OpenText> open_text(const std::string& path);               // find: what a tab has for a file

    // ── building ───────────────────────────────────────────────────────────
    void find_project();                                         // build: what the open folder can be asked to do
    void on_job(BuildPane::Kind kind);                           // build: Ctrl+Shift+B, and the buttons
    void save_these_then(std::vector<TabPtr> tabs, Then then);   // build: `then` only if every one is saved
    void on_problem(const core::Problem& p);                     // build: to its line, wherever that is by now
    void on_built(const std::string& verdict);                   // build
    void on_show_build();                                        // build: Ctrl+Shift+M
    void close_build();                                          // build
    void show_below(Gtk::Widget* which);                         // build: the search, the build, the debugger, the terminal or nothing

    // ── debugging ──────────────────────────────────────────────────────────
    void on_debug();                                             // debug: F5: start, or go on
    void start_debug(const std::string& line);                   // debug
    void on_step(core::Dap::Step how);                           // debug: F10, F11, Shift+F11
    void on_debug_pause();                                       // debug: F6
    void on_debug_stop();                                        // debug: Shift+F5
    void on_show_debug();                                        // debug
    void open_debug();                                           // debug: the panel, with the best guess in it
    void close_debug();                                          // debug
    void follow_debug();                                         // debug: the panel is the open folder's
    std::string debug_folder() const;                            // debug
    void on_debug_news();                                        // debug
    void on_stopped(const core::Dap::Now& now);                  // debug: go there
    void on_debug_ended(const core::Dap::Now& now);              // debug
    void on_bound(const std::map<std::pair<std::string, int>, core::Dap::Bound>& bound);   // debug: which lines have code
    std::string stand_in(const core::Dap::Now& now, int at);      // look: shows a call of the stack; says where it is
    void on_call(int at);                                        // look: chosen in the stack
    void ask_look(int frame = -1);                               // look: tells gdb what is to be shown
    void paint_look();                                           // look: the variables and the stack
    void on_open_var(const std::string& path, bool open);        // look
    void on_more_vars(const std::string& path);                  // look
    void on_watch(const std::string& what);                      // look
    void on_watch_here();                                        // look: what is selected in the text, or the name at the caret
    void forget_debugged();                                      // debug
    void stand_nowhere();                                        // debug
    void paint_debug();                                          // debug
    void on_breakpoint(int line);                                // debug: Ctrl+F9, in the tab in front
    void on_plan_changed(const std::string& id, const std::string& path);   // debug
    void paint_stops(Tab& tab);                                  // debug
    void settle_stops(const Tab& tab);                           // debug
    static void settle_on_disk(core::DebugPlan& plan, const Tab& tab);   // debug: a text let go unsaved
    core::Dap::Stops stops_for_gdb();                            // debug
    const std::string& built_text(const std::string& path);      // debug: what the program was built from
    int  line_now(const std::string& path, int line);            // debug
    std::string debug_file() const;                              // debug
    void save_plan();                                            // debug
    bool ask_about_debug();                                      // debug: at quitting

    // ── the terminal ───────────────────────────────────────────────────────
    void on_terminal();                                          // terminal: Ctrl+`
    void close_terminal();                                       // terminal
    bool key_for_terminal(Gtk::EventControllerKey& keys, guint key, Gdk::ModifierType state);   // terminal: true = it has had it. And F10, from the menu
    bool ask_about_terminal();                                   // terminal: at quitting, if something runs in it

    // ── formatting ─────────────────────────────────────────────────────────
    void on_format();                                            // format: Ctrl+Shift+I
    void save_to(const TabPtr& tab, const std::string& path, Then then);        // format: first, if it is switched on; then write_to
    // format: `then` gets what came of it, and whether the text had changed by then (and was left alone).
    void start_format(const TabPtr& tab, const core::Formatter& f, const std::string& path, std::chrono::milliseconds most,
                      std::function<void(const core::Formatted&, bool stale)> then);
    void show_missing(const core::Formatter& f);                 // format: the line that installs it
    void offer_line(const std::string& heading, const std::string& what, const std::string& line,
                    const std::string& lead = "This installs it:");   // format: to copy
    void on_format_on_save(const core::Formatter& f, bool on);   // format: a switch
    void paint_format();                                         // format: the switches

    // ── git ────────────────────────────────────────────────────────────────
    void follow_git();                                           // git: the repositories in view
    void on_git_news();                                          // git
    FolderPane::GitLook git_look(const std::string& path) const; // git: for the tree
    void mark_lines();                                           // git: in the margin of the tab in front
    void mark_lines_soon();                                      // git

    // ── comparing ──────────────────────────────────────────────────────────
    void on_compare(const std::string& path);                    // compare: with the last commit; again: back to the text
    void hand_to_plunk(const std::string& path, const core::GitState& state, const std::string& name);   // compare: if it is JSON on both sides
    void compare_here(const std::string& path);                  // compare: in its tab
    void show_comparison(const TabPtr& tab, const std::shared_ptr<const core::Comparison>& c);           // compare
    void no_comparison(const TabPtr& tab, const std::string& why);                                       // compare
    void end_comparison(const TabPtr& tab);                      // compare: the text again

    // ── language help ──────────────────────────────────────────────────────
    bool checks_typing() const;                                  // help
    bool offers_typing() const;                                  // help
    void follow_help();                                          // help: which files the servers know of
    void on_help_news(const std::string& path, bool faults);     // help
    void paint_help();                                           // help: the status line's part
    void on_help_asked();                                        // help: a click on that
    void on_step_fault(int by);                                  // help: Ctrl+F8
    void help_missing(const core::Server& s);                    // help
    void help_unable(const core::Server& s);                     // help: nor what it needs

    // ── names in the code ─────────────────────────────────────────────────────
    bool knows_names();                                          // names: is there a server for the tab in front? Says so if not
    void on_answer(const core::Lsp::Answer& a);                  // names: whatever was asked
    void on_definition();                                        // names: F12
    void on_defined(const core::Lsp::Answer& a);                 // names
    void on_uses();                                              // names: Shift+F12
    void on_used(const core::Lsp::Answer& a);                    // names
    void stop_uses();                                            // names: no more waiting for the rest of them
    void on_explain();                                           // names: Ctrl+F1
    void on_hover_wanted(const Tab& tab, int at);                // names: the mouse rests on one
    void on_complete();                                          // names: Ctrl+Space
    bool on_offers_wanted(const Tab& tab, int at, int from);     // names: something was typed
    void on_rename_name();                                       // names: F2
    void on_rename_to(const std::string& now);                   // names: once the whole project has been read
    void on_renamed(const core::Lsp::Answer& a);                 // names: asks first, if places may be missing
    struct Renamed { std::string path, was, now, flags, suffixes, where; };
    void write_rename(const Renamed& done, std::vector<core::choices::FileEdits> all);   // names: one undo step
    void look_for_rest(const std::string& was, const std::string& root, const std::string& files, const std::string& said);   // names: where the old name still is
    void close_rename();                                         // names
    void names_changed();                                        // names: the text did
    void own_names(std::vector<core::FileHits>& files) const;    // names: a file as its tab calls it
    void leave();                                                // names: a jump from here; Alt+Left comes back
    void on_trail(bool forward);                                 // names

    // ── the info ───────────────────────────────────────────────────────────
    void show_info(bool shown);                                  // info: Shift+F9
    void on_selected(const std::string& path);                   // info: "" is the tab in front
    void info_soon();                                            // info
    void look_info();                                            // info: on a thread
    void paint_info();                                           // info
    std::string commit_key() const;                              // info
    void ask_commit();                                           // info: who changed it last

    // ── the disk ───────────────────────────────────────────────────────────
    void check_disks();                                          // disk: every tab, if its file looks touched
    void check_disk(const TabPtr& tab);                          // disk: reload, ask, or say it is gone
    void reload(const TabPtr& tab, const core::TextFile& now);   // disk
    void mark_saved(const TabPtr& tab);                          // disk
    void mark_parted(const TabPtr& tab);                         // disk
    void keep_soon();                                            // disk
    void keep_now();                                             // disk: the unsaved text of each tab marked keep_due
    void let_go(const TabPtr& tab);                              // disk: its kept copy isn't needed any more
    void not_kept(const std::string& why);                       // disk
    void end_keeping();                                          // disk: closing, with every question answered
    void on_told_to_stop();                                      // disk: closing, with no time to ask
    void offer_unsaved();                                        // disk: what a crash left, at the start
    void bring_back(const core::Unsaved& u);                     // disk

    // ── the preview ────────────────────────────────────────────────────────
    void on_preview();                                           // preview: Ctrl+Shift+V
    bool preview_wanted() const;                                 // preview: for the tab in front, if it has one
    void follow_preview();                                       // preview: another tab, or another name
    void on_preview_web();                                       // preview: scripts and the web, for this file
    void on_preview_link(const std::string& uri);                // preview: to a heading, a tab or the browser

    // ── helpers ────────────────────────────────────────────────────────────
    void say(const std::string& message);                        // helper: the status line, for a while
    void update_title();                                         // helper
    void update_status();                                        // helper
    void update_undo();                                          // helper
    void note_recent(const std::string& path);                   // helper
    void paint_recents();                                        // helper: the submenu and the welcome page
    std::string recents_file() const;                            // helper
    std::string load_settings();                                 // helper: what is wrong with them, or ""
    std::string chosen_palette() const;                          // helper: its id
    void paint_palettes();                                       // helper: the submenu
    void paint_settings();                                       // helper: the window, if there is one
    static std::string with_tilde(const std::string& path);      // helper
    void paint_choices();                                        // helper: "Undo Rename ..." in the menu
    bool focus_is_text();                                        // helper: a text box has its own Ctrl+Z
    std::string settings_file() const;                           // helper
    std::string session_file() const;                            // helper

    widgets::Button     m_about_button;          // the logo
    widgets::Button     m_tree_button;
    widgets::Button     m_open_button;
    widgets::Button     m_save_button;
    widgets::Button     m_preview_button;
    widgets::Button     m_build_button;
    widgets::Button     m_terminal_button;
    widgets::Button     m_info_button;
    widgets::MenuButton m_menu_button;

    widgets::Box        m_body;
    widgets::Overlay    m_overlay;      // quick open floats here
    widgets::Box        m_across;       // all of this | the info
    InfoPane            m_info;
    widgets::Paned      m_paned;        // the tree | the stack
    FolderPane          m_tree;
    QuickOpenBox        m_quick;
    widgets::Stack      m_stack;        // "welcome" | "tabs"
    widgets::Paned      m_split;        // what is above m_below
    widgets::Paned      m_pair;         // the stack | the preview
    PreviewPane         m_preview;
    WelcomePage         m_welcome;
    widgets::Box        m_text_side;    // the strip over the find bar
    widgets::Notebook   m_strip;
    FindBar             m_find;
    GoBar               m_go;           // there too, never both
    RenameBar           m_rename;       // and there
    LanguageBox         m_language_box; // floats, as quick open does
    widgets::Box        m_below;        // one of the next four
    SearchPane          m_search;
    BuildPane           m_build;
    DebugPane           m_debug_pane;
    TerminalPane        m_terminal;
    widgets::Box        m_status;
    widgets::Label      m_status_left;  // the path, or what say() said
    widgets::Label      m_status_branch;
    widgets::Button     m_status_help;  // "2 errors"
    widgets::Label      m_status_place; // the caret
    widgets::Button     m_status_language;
    widgets::Label      m_status_right; // indenting, encoding, line endings, zoom

    core::Settings      m_settings;
    core::Files         m_files;
    core::Contents      m_contents;
    core::Languages     m_languages;
    core::DebugPlan     m_plan;
    core::Desk          m_desk{m_settings, m_files, m_contents, m_languages, m_plan};
    core::Choices       m_choices{m_desk};       // everything but typing, which has the text's own undo
    core::UnsavedRooms  m_rooms;                 // the kept copies: where,
    std::mutex          m_kept_lock;             // guards the next one
    std::string         m_kept_why;              // why they can't be kept
    std::string         m_not_kept;              // and what was said of it
    Glib::Dispatcher    m_kept_news;
    core::Keeper        m_keeper;                // and the thread that writes them
    Palettes            m_palettes;
    std::string         m_trouble;               // what is wrong with the palette, until it's mended

    std::shared_ptr<const core::Finder> m_finder;   // what the bar last looked for
    core::Project       m_project;               // of the open folder
    std::string         m_project_file;          // name.naomi; "" = no project is open
    bool                m_tree_blank = false;    // the tree is there, though no folder is
    std::map<std::string, std::string> m_built;  // path -> the text that was built, of the files opened since

    struct Debugging {
        std::string folder;                  // where it runs; without a program, the one the panel is about
        std::string name;                    // the program
        std::filesystem::file_time_type built{};              // when it was
        std::string note;                    // what may surprise: lines that don't fit
        std::map<std::string, std::string> texts;             // path -> what it was built from
        std::map<int, std::pair<std::string, int>> sent;      // breakpoint -> its line in that
        std::map<std::pair<std::string, int>, core::Dap::Bound> bound;   // and what gdb made of it
        std::set<int> settled;               // those that have been moved to where there is code
        core::Dap::State seen = core::Dap::State::Starting;   // as painted
        bool        stopping = false;        // by us
        int         stops = 0;               // of Dap::Now, as last seen
        std::string where;                   // the sentence about it
        std::string path;                    // where it stands,
        int         line = 0;                // in the text it was built from; 0: nowhere
        bool        first = true;            // or only waits, for what it called
    };
    Debugging           m_debug;
    bool                m_plan_due = false;      // to be saved
    std::map<std::string, int> m_open_vars;      // path -> how many of what is in it. They stay open from stop to stop
    Glib::Dispatcher    m_debug_news;
    sigc::connection    m_debug_calm;
    std::unique_ptr<core::Dap> m_dap;            // null: nothing is being debugged

    struct Lines {
        std::shared_ptr<const std::string> was;
        core::Format format;
        std::vector<core::LineChange> changes;
        std::shared_ptr<const core::Comparison> beside;   // if it was asked for
        std::string why;                     // there is no `was`
    };
    GitWatch            m_git;
    bool                m_git_missing = false;   // and that was said
    bool                m_lines_again = false;   // the text changed while the last ones were worked out
    std::size_t         m_lines_size = 0;        // of the text they were worked out for
    OnThread<Lines>     m_lines_work;
    enum class Handed { Yes, NotJson, Failed };
    OnThread<std::pair<Handed, std::string>> m_compare_work;   // and why

    LanguageHelp        m_help;
    std::vector<std::weak_ptr<Tab>> m_looked_at;   // the last one first
    struct Renaming { std::string path, was, now; int at = 0; };
    Renaming            m_renaming;              // from F2 until it is done; no path: nothing is
    struct Uses { std::string path; bool waiting = false, some = false; };   // waiting: for the project to be read; some: were asked for meanwhile
    Uses                m_uses;                  // what was last looked for
    bool                m_explaining = false;    // the hover asked for goes to the caret
    core::Trail         m_trail;
    OnThread<std::vector<core::FileHits>> m_rest_work;

    std::string         m_info_of;               // the row of the tree it is about; "" = the tab in front
    std::string         m_info_path;             // the file m_info_plain is about
    core::Info          m_info_plain;            // without git's part
    std::size_t         m_info_size = 0;         // of the text it counted
    bool                m_info_again = false;    // something changed while it was being looked at
    OnThread<core::Info> m_info_work;
    std::optional<core::Commit> m_commit;        // the last one that touched it
    std::string         m_commit_key;            // and of which file and history that is
    OnThread<std::optional<core::Commit>> m_commit_work;

    std::vector<TabPtr> m_tabs;                  // as the strip shows them
    TabPtr              m_tab;                   // the one in front; null on the welcome page
    std::vector<core::Session::Tab> m_closed;    // for Reopen, last at the back
    bool                m_restoring = false;     // the session is being put back: nothing is news
    bool                m_preview_on = false;    // the switch: a page beside every file that has one
    bool                m_share_set = false;     // the preview has had its width
    std::chrono::steady_clock::time_point m_preview_led;   // when the preview last scrolled the text
    core::Session       m_window;                // its size, the tree's width and the zoom, as last seen

    bool                m_quitting = false;   // already asked: really close now
    bool                m_end_terminal = false;   // asked too: what runs in it may be stopped
    bool                m_end_debug = false;      // and what is being debugged
    int                 m_dialogs = 0;        // open dialogs of ours
    std::vector<core::OpenTarget> m_waiting;  // files that arrived while one was open
    sigc::connection    m_say_timer, m_session_timer, m_keep_timer, m_lines_soon, m_info_timer;
    bool                m_check_later = false;   // the disk had news while a question was up
    std::string         m_said;

    std::vector<std::string>        m_recents;
    Glib::RefPtr<Gio::Menu>         m_recents_menu;
    Glib::RefPtr<Gio::Menu>         m_palette_menu;
    Glib::RefPtr<Gio::Menu>         m_choice_menu;
    Glib::RefPtr<Gio::SimpleAction> m_recents_clear, m_act_undo, m_act_redo;
    Glib::RefPtr<Gio::SimpleAction> m_act_palette, m_act_undo_choice, m_act_redo_choice;
    Glib::RefPtr<Gio::SimpleAction> m_act_tree, m_act_show_all, m_act_wrap, m_act_reopen, m_act_save_project, m_act_close_project;
    Glib::RefPtr<Gio::SimpleAction> m_act_preview, m_act_preview_web, m_act_info, m_act_check;

    std::vector<std::pair<const core::Formatter*, Glib::RefPtr<Gio::SimpleAction>>> m_act_format;   // on save, by language

    std::unique_ptr<AboutWindow>     m_about;       // built once, hidden on close
    std::unique_ptr<SettingsWindow>  m_settings_window;   // the same
    std::unique_ptr<ShortcutsDialog> m_shortcuts;   // the same
};

}  // namespace naomi
