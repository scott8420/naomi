#pragma once
// WelcomePage -- s002, the document-lifecycle stone (from Noodle s016): what
// the window shows while no file is open. Centred on the skin's gradient: the
// app logo, a heading, a line under it, New / Open... / Open Folder..., and
// the recent documents (the same list and labels as File > Open recent).
//
// It owns no rules. The Shell wires the callbacks to its own verbs, so
// "Save changes?" and "a gone recent is pruned" stay where they already are.
// A seeded app changes the words in Texts and keeps the rest.
#include "widgets/Widgets.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace naomi {

class WelcomePage : public widgets::Box {
public:
    struct Texts {
        std::string icon     = "naomi-logo-symbolic";
        std::string heading  = "No document open";
        std::string line     = "Start a new one, or open one you made before.";
        std::string recent   = "Recent documents";
        std::string new_verb = "New";
    };

    WelcomePage(std::string_view name, Texts texts);

    // `paths` most recent first; `labels` from core::recents_labels.
    void set_recents(const std::vector<std::string>& paths, const std::vector<std::string>& labels);
    void focus_first();   // the keyboard on New

    std::function<void()>                   on_new, on_open, on_open_folder, on_new_project, on_open_project;
    std::function<void(const std::string&)> on_recent;

private:
    widgets::ScrolledWindow m_scroller;
    widgets::Box    m_column;
    widgets::Label  m_recent_title;
    widgets::Box    m_recent_list;
    widgets::Button m_new;
    widgets::Button m_open;
    widgets::Button m_open_folder;
    widgets::Button m_new_project;
    widgets::Button m_open_project;
};

}  // namespace naomi
