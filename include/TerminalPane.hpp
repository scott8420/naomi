#pragma once
#include "core/Palette.hpp"
#include "widgets/Widgets.hpp"

#include <giomm/cancellable.h>
#include <gtkmm/eventcontrollerkey.h>

#include <chrono>
#include <functional>
#include <string>

#include <sys/types.h>

// ─────────────────────────────────────────────────────────────────────────────
// TerminalPane -- Ctrl+`: your own shell, in a panel below the text.
//
// TerminalPane.cpp is the only file that includes vte/, and has ProgramView too. VTE starts the shell too,
// not core/Proc, because it needs what Proc takes away: a terminal. The shell stays
// when the panel is shut, and ends with Naomi.
// ─────────────────────────────────────────────────────────────────────────────
typedef struct _VteTerminal VteTerminal;

namespace naomi {

class TerminalPane : public widgets::Box {
public:
    explicit TerminalPane(std::string_view name);
    ~TerminalPane() override;
    static std::string library_version();            // for the About window

    void open(const std::string& folder);          // shown: starts a shell there, if there is none, and takes the keyboard
    void set_home(const std::string& folder);      // the project's folder, for the button; "" = none
    std::string running() const;                   // what would be cut short; "" = nothing
    bool has_keyboard() const;
    void send_key(Gtk::EventControllerKey& from);  // the one it is handling, straight to the shell
    void copy();
    void paste();
    void wear(const core::Palette& p);
    void font(const std::string& name, int zoom);  // as look::font

    std::function<void(const std::string&)> on_say;
    std::function<void()> on_closed;               // the X, or the shell has ended
    std::function<void(int by)> on_zoom;           // Ctrl and the wheel

private:
    void build_view();
    void start(const std::string& folder);
    void ended(int status);
    void go_home();
    void look();                                   // where it is, what runs

    widgets::Box            m_row;
    widgets::Label          m_note;
    widgets::Button         m_home_button, m_shut;
    widgets::ScrolledWindow m_scroll;
    VteTerminal*            m_view = nullptr;      // m_scroll's
    std::string             m_home;
    pid_t                   m_pid = 0;             // the shell; 0 = none
    bool                    m_starting = false;
    bool                    m_stale = false;       // what it shows is a dead shell's
    double                  m_turned = 0;          // of the wheel, not yet a step
    std::chrono::steady_clock::time_point m_began;
    Glib::RefPtr<Gio::Cancellable> m_start = Gio::Cancellable::create();
    sigc::connection        m_clock;               // runs while it can be seen
};

}  // namespace naomi
