#pragma once
#include "core/Palette.hpp"
#include "widgets/Widgets.hpp"

#include <gtkmm/eventcontrollerkey.h>

#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// ProgramView -- the terminal a program being debugged reads and writes. Naomi
// starts nothing in it: gdb is told its name and gives it to the program.
//
// Its code is in TerminalPane.cpp, the only file that includes vte/.
// ─────────────────────────────────────────────────────────────────────────────
typedef struct _VteTerminal VteTerminal;

namespace naomi {

class ProgramView : public widgets::ScrolledWindow {
public:
    explicit ProgramView(std::string_view name);
    ~ProgramView() override;

    std::string begin(std::string& why);           // a new one, empty: its name, "/dev/pts/7". "": why not
    void end();                                    // what is in it stays to be read
    bool has_keyboard() const;
    void send_key(Gtk::EventControllerKey& from);
    void copy();
    void paste();
    void wear(const core::Palette& p);
    void font(const std::string& name, int zoom);

private:
    VteTerminal* m_view = nullptr;
    int          m_end = -1;                       // the program's end of it, held open: or it would be over
                                                   // as soon as nobody has it, which is so before the program starts
};

}  // namespace naomi
