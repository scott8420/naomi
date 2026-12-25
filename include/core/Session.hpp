#pragma once
#include <string>
#include <vector>

// core/Session -- how the window was left: the folder, the tabs in order, where
// the caret was, the tree. Kept in ~/.local/share/naomi/session.json.
namespace naomi::core {

inline constexpr int kLeastZoom = 50, kMostZoom = 300;

struct Session {
    struct Tab {
        std::string path;
        int line = 1, column = 1;
        bool reading = false;                  // its page was shown, though the switch was off
        bool operator==(const Tab&) const = default;
    };
    std::vector<Tab>         tabs;
    int                      active = -1;      // into tabs; -1 = none
    std::string              folder;           // "" = no folder open
    std::string              project;          // the open project's file; "" = none
    std::vector<std::string> expanded;
    bool                     tree_shown = true;
    bool                     tree_blank = false;      // it was left there, empty, when its folder was closed
    int                      tree_width = 250;
    bool                     preview_shown = false;   // for the files that have one
    int                      preview_share = 50;      // the text's part of the width, in hundredths
    bool                     info_shown = false;      // about the selected file
    int                      width = 1100, height = 760;
    bool                     maximized = false;
    int                      zoom = 100;       // the code's, in hundredths of its font's size
    bool operator==(const Session&) const = default;
};

// No file, or one that makes no sense: a fresh Session. Never throws.
Session load_session(const std::string& file);
bool    save_session(const std::string& file, const Session& s, std::string& why);

}  // namespace naomi::core
