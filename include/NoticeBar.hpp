#pragma once
#include "widgets/Widgets.hpp"

#include <functional>
#include <string>
#include <vector>

// NoticeBar -- a line above one tab's text, with what can be done about it. Not
// a dialog: a git pull can touch ten files, and none of it is that urgent.
namespace naomi {

class NoticeBar : public widgets::Box {
public:
    struct Choice { std::string label, tip; std::function<void()> run; };

    explicit NoticeBar(std::string_view name);
    void show(const std::string& what, const std::vector<Choice>& choices);   // instead of what it said before
    void hush();

private:
    Gtk::Label m_text;
    Gtk::Box   m_buttons;
};

}  // namespace naomi
