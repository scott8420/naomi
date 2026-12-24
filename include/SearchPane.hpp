#pragma once
#include "FindBar.hpp"
#include "core/Search.hpp"
#include "widgets/Widgets.hpp"

#include <giomm/liststore.h>
#include <glibmm/dispatcher.h>
#include <gtkmm/listview.h>
#include <gtkmm/singleselection.h>

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// SearchPane -- Ctrl+Shift+F: find in the folder, in a panel below the text.
//
// core::search_folder runs on a thread and its results arrive file by file, so
// the window never waits, and Stop stops it. With Replace on, each line shows
// what it would become, and a tick says whether it will.
//
// It also lists the places a language server found (core/Lsp), to go to.
//
// It changes no file: the edits go to the Shell, which runs them through the
// undo journal.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class SearchPane : public widgets::Box {
public:
    explicit SearchPane(std::string_view name);
    ~SearchPane() override;

    void open(bool replace, const std::string& selected);
    void clear();                              // stops, and forgets the results
    // Places that were found some other way: the uses of a name. They are only to go to.
    void show(const std::string& what, std::vector<core::FileHits> files, const std::string& note);
    void say(const std::string& note);         // the line of words above them
    bool showing() const { return m_given; }   // such places, and no search since
    void step(int by);                         // F4: the next result, whichever file it is in

    struct Place { std::string root; bool show_all = false; std::map<std::string, std::string> unsaved; };
    std::function<Place()> on_start;           // where to look
    std::function<void(const std::string& path, int line, int column, int length)> on_go;
    std::function<void(const std::string& what, const std::string& with, const std::vector<core::FileHits>& files,
                       const core::Finder& finder)> on_replace;
    std::function<void()> on_closed;

    void replaced(const std::string& summary);   // the results are used up

private:
    using File = std::shared_ptr<core::FileHits>;
    class Item;
    struct Line;                               // one recycled row widget

    void build_list();
    void start();
    void halt();                               // Stop
    void arrived();
    void add_rows(const File& file, std::vector<Glib::RefPtr<Item>>& out) const;
    void repaint();
    void paint(Line& line);
    void press(guint at);
    void fold(guint at, bool shut);
    void tick(const Glib::RefPtr<Item>& item, bool on);
    bool key(guint keyval, Gdk::ModifierType state);
    void select(guint at, bool focus);
    void note();                               // the line of words, and the Replace button
    void go_replace();
    bool replacing() const { return m_mode.get_active() && !m_given; }

    widgets::Box            m_row, m_with_row;
    widgets::Entry          m_what, m_only, m_with;
    SearchSwitches          m_switches;
    widgets::ToggleButton   m_mode;            // Replace on
    widgets::Button         m_go, m_shut, m_do;
    widgets::Label          m_note;
    widgets::ScrolledWindow m_scroller;
    Gtk::ListView           m_list;
    Glib::RefPtr<Gio::ListStore<Item>> m_items;
    Glib::RefPtr<Gtk::SingleSelection> m_selection;
    std::map<Gtk::Widget*, Line*>      m_lines;

    std::vector<File>                   m_files;       // the results
    std::set<const core::FileHits*>     m_folded;
    std::shared_ptr<const core::Finder> m_finder;      // what they are results of
    std::size_t                         m_hits = 0;
    core::SearchTally                   m_tally;
    bool                                m_running = false, m_stopped = false;
    bool                                m_given = false;   // see show()
    std::string                         m_said;        // instead of the count

    std::mutex                  m_lock;                // guards the five below
    std::vector<core::FileHits> m_found;
    core::SearchTally           m_found_tally;
    bool                        m_found_end = false;
    bool                        m_told = false;        // one word at a time: a full pipe would block the thread
    int                         m_found_run = 0;
    int                         m_run = 0;             // which search is wanted
    Glib::Dispatcher            m_news;
    std::jthread                m_thread;              // last: stopped and joined first
};

}  // namespace naomi
