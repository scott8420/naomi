#pragma once
#include "widgets/Widgets.hpp"

#include <functional>
#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// GoBar -- Ctrl+G, under the text where the find bar is: a line, or line:column,
// and Enter. What a place looks like is core/LineEdits.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class GoBar : public widgets::Box {
public:
    explicit GoBar(std::string_view name);
    void open(int line, int lines);     // where the caret is, and how many there are

    std::function<void(int line, int column)> on_go;
    std::function<void()>                     on_closed;

private:
    widgets::Label  m_label, m_note;
    widgets::Entry  m_entry;
    widgets::Button m_shut;
};

}  // namespace naomi
