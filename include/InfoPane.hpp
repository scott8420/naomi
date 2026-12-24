#pragma once
#include "core/FileInfo.hpp"
#include "widgets/Widgets.hpp"

#include <gtkmm/grid.h>
#include <gtkmm/revealer.h>

#include <functional>
#include <string_view>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// InfoPane -- what there is to know about the selected file, in a panel pulled out
// of the right edge. It shows core::Info and knows nothing else; the Shell says
// which file (Shell_info.cpp). It sits beside the text, not over it, because it
// stays out while you go from file to file.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class InfoPane : public widgets::Revealer {
public:
    explicit InfoPane(std::string_view name);

    void pull(bool out);
    bool out() const { return get_reveal_child(); }
    void show(const core::Info& info);

    std::function<void()> on_closed;                  // the x, or Esc in it

private:
    void build();                                     // the rows of m_info, from nothing

    core::Info               m_info;
    widgets::Box             m_panel, m_head, m_list;
    widgets::Label           m_title, m_name, m_note;
    widgets::Button          m_shut;
    widgets::ScrolledWindow  m_scroller;
    std::vector<Gtk::Label*> m_values;                // every section's, in order; m_list owns them
};

}  // namespace naomi
