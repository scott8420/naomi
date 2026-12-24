#pragma once
#include "widgets/Widgets.hpp"

#include <gtkmm/listbox.h>

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// LanguageBox -- what to colour this file as, when its name doesn't say or says
// the wrong thing. It floats over the text like QuickOpenBox: type part of the
// name, Enter. The first row gives the choice back to the file's name.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class LanguageBox : public widgets::Box {
public:
    using Named = std::pair<std::string, std::string>;   // name, id

    explicit LanguageBox(std::string_view name);

    // `by_name`: what the file's name says. `chosen`: the id given by hand, or "".
    void start(const std::vector<Named>& languages, const std::string& by_name, const std::string& chosen);
    void stop();                                          // hides it

    std::function<void(const std::optional<std::string>& id, const std::string& title)> on_choose;   // nothing: by its name
    std::function<void()> on_closed;                      // the keyboard is free

private:
    void find();
    void choose(int row);
    void select(int row);

    widgets::Entry           m_entry;
    widgets::ScrolledWindow  m_scroller;
    Gtk::ListBox             m_list;
    std::vector<Named>       m_all;                       // "" is by name
    std::vector<std::size_t> m_shown;
    std::string              m_chosen;
};

}  // namespace naomi
