#pragma once
#include "core/QuickOpen.hpp"
#include "widgets/Widgets.hpp"

#include <glibmm/dispatcher.h>
#include <gtkmm/listbox.h>

#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// QuickOpenBox -- Ctrl+P: type part of a name, Enter. It floats over the text.
//
// The folder is read afresh on a thread each time it opens, so it is never out
// of date and never in the way: until that is done it searches the last list.
// "main.cpp:120" goes to the line.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class QuickOpenBox : public widgets::Box {
public:
    explicit QuickOpenBox(std::string_view name);
    ~QuickOpenBox() override;

    // `recent`: full paths, offered while nothing is typed, and all there is
    // when no folder is open ("").
    void start(const std::string& root, bool show_all, const std::vector<std::string>& recent);
    void stop();                                   // hides it

    std::function<void(const std::string& path, int line, int column)> on_open;
    std::function<void()> on_closed;               // Esc, or a click elsewhere: the keyboard is free

private:
    void find();
    void choose(int row);
    void move(int by);
    void arrived();                                // the thread's list is here
    std::string full(const std::string& shown) const;

    widgets::Entry          m_entry;
    widgets::ScrolledWindow m_scroller;
    Gtk::ListBox            m_list;
    widgets::Label          m_note;

    std::string              m_root;
    bool                     m_all = false;
    std::vector<std::string> m_recent, m_shown;
    core::QuickOpen          m_files;
    std::string              m_files_of;           // the root m_files came from
    bool                     m_reading = false, m_cut = false;

    std::mutex               m_lock;               // guards the three below
    std::vector<std::string> m_found;
    bool                     m_found_cut = false;
    int                      m_found_run = 0;
    int                      m_run = 0;            // which reading is wanted
    Glib::Dispatcher         m_done;
    std::jthread             m_thread;             // last: stopped and joined first
};

}  // namespace naomi
