#pragma once
#include "core/BuildLog.hpp"
#include "core/Palette.hpp"
#include "core/Project.hpp"
#include "widgets/Widgets.hpp"

#include <giomm/liststore.h>
#include <glibmm/dispatcher.h>
#include <gtkmm/listview.h>
#include <gtkmm/singleselection.h>

#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// BuildPane -- Ctrl+Shift+B: the project's own scripts, in a panel below the text.
//
// A script runs on a thread through core/Proc and its output comes here ten times
// a second; core/BuildLog finds the errors in it. One at a time. The Shell is asked
// before anything runs, because files may have to be saved first.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class BuildPane : public widgets::Box {
public:
    explicit BuildPane(std::string_view name);
    ~BuildPane() override;

    enum class Kind { Build, Selftest, Install };

    void set_project(const core::Project& p);  // which buttons there are
    void run(const core::Job& job, const std::string& folder);
    void halt();
    bool running() const { return m_running; }
    bool release() const { return m_release.get_visible() && m_release.get_active(); }
    void step(int by);                         // F8: the next error or warning
    void wear(const core::Palette& p);         // the output's colours
    void focus_first();

    std::function<void(Kind)> on_job;                       // a button
    std::function<void(const core::Problem&)> on_go;
    std::function<void(const std::string& verdict)> on_ended;
    std::function<void(const std::string&)> on_say;
    std::function<void()> on_closed;

private:
    class Item;
    struct Line;                               // one recycled row widget

    void build_list();
    void build_output();
    void arrived();
    void append(const std::vector<std::string>& lines);
    void list_new();                           // the problems that weren't listed yet
    void ended(const core::Ran& r);
    void paint(Line& line);
    void press(guint at);
    void click_output(double x, double y);
    void show_output(bool on);
    void note();

    widgets::Box            m_row;
    widgets::Button         m_build, m_selftest, m_install, m_stop, m_shut;
    widgets::ToggleButton   m_release, m_problems_on, m_output_on;
    widgets::Label          m_note;
    widgets::Stack          m_pages;           // "problems" | "output"
    widgets::ScrolledWindow m_problems_scroll, m_output_scroll;
    Gtk::ListView           m_list;
    widgets::TextView       m_output;
    Glib::RefPtr<Gio::ListStore<Item>> m_items;
    Glib::RefPtr<Gtk::SingleSelection> m_selection;
    std::map<Gtk::Widget*, Line*>      m_lines;
    Glib::RefPtr<Gtk::TextTag>  m_error_tag, m_warning_tag, m_note_tag, m_said_tag;
    Glib::RefPtr<Gtk::TextMark> m_end;

    core::BuildLog  m_log;                     // of the last run
    std::string     m_title, m_verdict;
    bool            m_running = false, m_stopping = false;
    bool            m_chosen = false;          // the user picked a page during this run: leave it
    bool            m_painting = false;
    bool            m_to_end = true;           // the output stays at its end, until they scroll up to read
    std::size_t     m_dropped = 0;             // lines of output not kept
    std::chrono::steady_clock::time_point m_began;
    sigc::connection m_clock;

    std::mutex                  m_lock;        // guards the four below
    std::condition_variable_any m_room;
    std::string                 m_heard;
    std::optional<core::Ran>    m_ran;
    bool                        m_told = false;
    Glib::Dispatcher            m_news;
    std::jthread                m_thread;      // last: stopped and joined first
};

}  // namespace naomi
