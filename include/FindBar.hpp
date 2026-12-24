#pragma once
#include "core/Search.hpp"
#include "widgets/Widgets.hpp"

#include <functional>
#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// FindBar -- Ctrl+F and Ctrl+H, under the text. It only asks: what is typed,
// next, previous, replace. The Shell passes that on to the tab in front.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

// The three switches, the same in both places that search.
struct SearchSwitches {
    explicit SearchSwitches(const std::string& name);
    void add_to(Gtk::Box& box);
    void read(core::Query& q) const;
    void on_change(const std::function<void()>& f);
    widgets::ToggleButton cases, word, regex;
};

class FindBar : public widgets::Box {
public:
    explicit FindBar(std::string_view name);

    // `selected` goes in the box, unless it is "" (then what was there stays).
    void open(bool replace, const std::string& selected);
    void shut();

    core::Query query() const;
    std::string with() const { return m_with.get_text(); }

    // at: which match is selected, 0 = none; count: -1 = still counting.
    void show_count(int at, int count);
    void show_trouble(const std::string& what);

    std::function<void()>         on_query;     // it changed
    std::function<void(int by)>   on_step;
    std::function<void(bool all)> on_replace;
    std::function<void()>         on_closed;

private:
    widgets::Box    m_find_row, m_with_row;
    widgets::Entry  m_what, m_with;
    SearchSwitches  m_switches;
    widgets::Label  m_note;
    widgets::Button m_prev, m_next, m_shut, m_one, m_all;
};

}  // namespace naomi
