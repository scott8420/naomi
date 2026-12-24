#pragma once
#include "widgets/Widgets.hpp"

#include <functional>
#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// RenameBar -- F2 on a name in the code, under the text where the find bar is: what it
// is to be called, and Enter. Finding the places is the language server's work,
// writing them core/Contents'.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class RenameBar : public widgets::Box {
public:
    explicit RenameBar(std::string_view name);
    void open(const std::string& was);
    void busy(const std::string& what);         // it is being done: what is waited for
    void trouble(const std::string& why);       // it wasn't; another name can be tried

    std::function<void(const std::string& now)> on_rename;
    std::function<void()>                       on_closed;

private:
    void note(const std::string& text, bool wrong);

    widgets::Label  m_label, m_note;
    widgets::Entry  m_entry;
    widgets::Button m_go, m_shut;
    std::string     m_was;
};

}  // namespace naomi
