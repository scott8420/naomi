#pragma once
#include "EditorPane.hpp"
#include "core/Compare.hpp"
#include "widgets/Widgets.hpp"

#include <sigc++/connection.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>

// ─────────────────────────────────────────────────────────────────────────────
// ComparePane -- the last commit on the left, the text as it is on the right, row
// by row, scrolling as one. Only to look at. It stands where the tab's text does
// (Tab::compare); the Shell says what to compare (Shell_compare.cpp).
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class ComparePane : public widgets::Box {
public:
    explicit ComparePane(const std::string& name);
    ~ComparePane() override;

    struct Look { std::string path, language; bool plain = false; };   // as set_language_for wants them
    // The first time it goes to the first change; later it stays where it was.
    void show(std::shared_ptr<const core::Comparison> c, const Look& look);
    void set_titles(const std::string& was, const std::string& now, const std::string& note);
    void step(int by);                          // the next change, or the one before
    void focus_text();
    void wear();
    void resize(const std::function<void()>& change);   // see EditorPane

    std::function<void()>         on_closed;    // the x, or Esc
    std::function<void(int line)> on_edit;      // Enter: this line, in the text
    std::function<void(int by)>   on_zoom;

private:
    void lead(EditorPane& pane);                // this one is scrolled, the other follows
    void follow();
    void place(int row);                        // the caret is there now
    void go_to(int row);
    EditorPane& other() { return m_lead == &m_now ? m_was : m_now; }

    std::shared_ptr<const core::Comparison> m_c;
    int             m_row = 1;
    bool            m_loading = false;

    widgets::Box    m_bar, m_sides, m_left, m_right;
    widgets::Label  m_note, m_count, m_was_title, m_now_title;
    widgets::Button m_prev, m_next, m_shut;
    EditorPane      m_was, m_now;
    EditorPane*     m_lead = nullptr;
    sigc::connection m_soon;
};

}  // namespace naomi
