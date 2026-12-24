#pragma once
#include "core/Git.hpp"
#include "core/Workspace.hpp"
#include "widgets/Widgets.hpp"

#include <giomm/filemonitor.h>
#include <giomm/liststore.h>
#include <giomm/simpleaction.h>
#include <gtkmm/listview.h>
#include <gtkmm/popover.h>
#include <gtkmm/popovermenu.h>
#include <gtkmm/singleselection.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// FolderPane -- the tree on the left. It shows core::FolderTree's rows in a
// ListView (rows are recycled, so a folder of ten thousand files is fine) and
// watches the folders that are showing, so it follows the disk by itself.
//
// A `<name>-project` says so: its code, docs, scripts and backups come first and
// look like what they are. Under the title, HANDOFF, RULES and ARC, those there are.
//
// It changes no file. The menu, F2, Delete and the name box end in a callback,
// and the Shell runs the verb through the undo journal.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class FolderPane : public widgets::Box {
public:
    explicit FolderPane(std::string_view name);
    ~FolderPane() override;

    void open(const std::string& root, const std::vector<std::string>& expanded = {});   // "" = none
    const std::string& root() const { return m_tree.root(); }
    std::vector<std::string> expanded() const { return m_tree.expanded(); }
    std::vector<std::string> open_folders() const { return m_tree.watched(); }   // the root too
    const core::Layout& layout() const { return m_tree.layout(); }
    void show_all(bool on);

    void refresh();                                   // read the disk now, not in a moment
    void moved(const std::string& from, const std::string& to);
    void select(const std::string& path);             // opens the way to it
    void focus_list();
    std::string selected() const;                     // "" = nothing

    std::function<void(const std::string& path)> on_open;
    std::function<void(const std::string& folder, const std::string& name, bool is_folder)> on_new;
    std::function<void(const std::string& path, const std::string& name)> on_rename;
    std::function<void(const std::string& path)> on_duplicate, on_trash, on_copy_path;
    std::function<void(const std::string& path)> on_compare, on_info;
    std::function<void(const std::string& path)> on_selected;   // another row, or "" for none
    std::function<void(const std::string& message)> on_say;

    // What git says of a path; a repository's own folder has a branch, too.
    struct GitLook { core::GitMark mark = core::GitMark::None; std::string branch, summary; };
    std::function<GitLook(const std::string& path)> git_look;
    void repaint();                                   // it says something else now
    std::function<void()> on_folders;                 // other folders are open
    std::function<void()> on_written;                 // something in one of them was

private:
    class Item;
    struct Line;                                      // one recycled row widget

    void build_list();
    void build_menu();
    void paint_head();
    void sync();                                      // the tree's rows -> the ListView's, touching only what changed
    void watch();
    void paint(Line& line);
    void press(const std::string& path);              // open it, or open / shut it
    bool key(guint keyval, Gdk::ModifierType state);
    void toggle(const core::FolderTree::Row& row);
    void go_to_row(int row, bool focus);
    void show_menu(const std::string& path, double x, double y);
    void ask_name(const std::string& heading, const std::string& button, const std::string& folder,
                  const std::string& now, std::function<void(const std::string&)> then);
    std::string target_folder() const;                // where "New" makes things
    Gdk::Rectangle place_of(const std::string& path);

    core::FolderTree  m_tree;
    std::string       m_target;                       // what the menu is about; "" = the folder itself
    bool              m_gone = false;

    widgets::Box            m_head;
    widgets::Label          m_title, m_branch;
    widgets::Button         m_new_file, m_new_folder;
    widgets::Box            m_papers;
    std::vector<std::unique_ptr<widgets::Button>> m_paper;   // as core::papers()
    widgets::ScrolledWindow m_scroller;
    Gtk::ListView           m_list;
    Glib::RefPtr<Gio::ListStore<Item>>       m_items;
    Glib::RefPtr<Gtk::SingleSelection>       m_selection;
    std::map<Gtk::Widget*, Line*>            m_lines;    // every row widget there is
    Gtk::PopoverMenu                         m_menu;
    Gtk::Popover                             m_name_box;
    std::vector<Glib::RefPtr<Gio::SimpleAction>> m_on_item;   // greyed when the menu is about the folder itself
    Glib::RefPtr<Gio::SimpleAction>          m_act_duplicate, m_act_compare;

    std::map<std::string, Glib::RefPtr<Gio::FileMonitor>> m_watches;
    sigc::connection m_soon;
};

}  // namespace naomi
