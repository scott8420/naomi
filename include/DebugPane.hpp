#pragma once
#include "ProgramView.hpp"
#include "widgets/Widgets.hpp"

#include <giomm/menu.h>

#include <functional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// DebugPane -- F5: what is being debugged, in a panel below the text. The line that
// starts it, the buttons, where it stands, and its own terminal.
//
// It knows nothing of gdb: a button is a callback, and the Shell paints it.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class DebugPane : public widgets::Box {
public:
    explicit DebugPane(std::string_view name);

    enum class Look { None, Starting, Running, Stopped };
    enum class Press { Start, Pause, Over, Into, Out, Stop };   // Start: or continue
    void paint(Look look);
    void note(const std::string& text, bool bad = false);

    std::string line() const;                      // as it is typed now
    void set_line(const std::string& line);
    void focus_line();
    bool in_line() const;                          // is the keyboard in it?

    ProgramView program;

    std::function<void(Press)> on_press;
    std::function<std::vector<std::string>()> built;   // what could be meant, for the button beside the line
    std::function<void()> on_closed;

private:
    void list_built();

    widgets::Box        m_row;
    widgets::Entry      m_line;
    widgets::MenuButton m_built;
    widgets::Button     m_start, m_pause, m_over, m_into, m_out, m_stop, m_shut;
    widgets::Label      m_note;
    Glib::RefPtr<Gio::Menu> m_list = Gio::Menu::create();
};

}  // namespace naomi
