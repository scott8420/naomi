#include "Shell.hpp"
#include "core/Terminal.hpp"

#include <glibmm/main.h>
#include <glibmm/miscutils.h>

// Shell_terminal.cpp -- THE TERMINAL. When it shows, where it starts, and which
// keys are the shell's while the keyboard is in it. The rules are core/Terminal's.

namespace naomi {

void Shell::on_terminal() {  // terminal: Ctrl+`
    if (m_terminal.get_visible() && m_terminal.has_keyboard()) { close_terminal(); return; }
    show_below(&m_terminal);
    m_terminal.open(core::terminal_folder(core::find_layout(m_tree.root()).code, m_tree.root(), m_tab ? m_tab->doc.path : "",
                                          Glib::get_home_dir()));
}

void Shell::close_terminal() {  // terminal: whatever runs goes on
    if (!m_terminal.get_visible()) return;
    show_below(nullptr);
    focus_text();
}

// The window sees each key first, and its shortcuts would come next: Ctrl+W would
// close a tab and not take back a word.
bool Shell::key_for_terminal(Gtk::EventControllerKey& keys, guint key, Gdk::ModifierType state) {  // terminal
    // GTK gives F10 to a menu, or to the header bar, before any shortcut is looked at.
    if (key == GDK_KEY_F10 && m_dap && !(static_cast<unsigned>(state) & gtk_accelerator_get_default_mod_mask())) {
        on_step(core::Dap::Step::Over);
        return true;
    }
    const bool ours = m_debug_pane.program.has_keyboard();
    if (!ours && !m_terminal.has_keyboard()) return false;
    auto& program = m_debug_pane.program;
    const auto has = [state](Gdk::ModifierType one) { return (state & one) == one; };
    const core::Held held{has(Gdk::ModifierType::CONTROL_MASK), has(Gdk::ModifierType::SHIFT_MASK), has(Gdk::ModifierType::ALT_MASK)};
    if (held.ctrl && held.shift && !held.alt) {   // as in every terminal; the second is the preview's elsewhere
        const auto low = gdk_keyval_to_lower(key);
        if (low == GDK_KEY_c) { if (ours) program.copy(); else m_terminal.copy(); return true; }
        if (low == GDK_KEY_v) { if (ours) program.paste(); else m_terminal.paste(); return true; }
    }
    const char* name = gdk_keyval_name(key);
    if (!name || !core::terminal_first(name, held)) return false;
    if (ours && core::is_debug_key(name, held)) return false;   // F5 to F11 are about the program, and not for it
    if (ours) program.send_key(keys); else m_terminal.send_key(keys);
    return true;
}

// Quitting would end it. True: they are being asked, don't close yet.
bool Shell::ask_about_terminal() {  // terminal
    const std::string busy = m_terminal.running();
    if (busy.empty() || m_end_terminal) return false;
    if (m_dialogs > 0) return true;
    ask("Quit while " + busy + " is running?", "It is running in Naomi's terminal, and would be stopped.", {"Cancel", "Quit"},
        [this](int answer) {
            m_quitting = false;   // backing out: ask about unsaved files again next time
            if (answer != 1) return;
            m_quitting = m_end_terminal = true;
            Glib::signal_idle().connect_once([this] { close(); });
        });
    return true;
}

}  // namespace naomi
