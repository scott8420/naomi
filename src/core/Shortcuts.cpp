#include "core/Shortcuts.hpp"

#include <algorithm>
#include <cctype>
#include <map>

namespace naomi::core {

// ─────────────────────────────────────────────────────────────────────────────
// Accel formatting
// ─────────────────────────────────────────────────────────────────────────────
namespace {

std::string lower(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (char c : s) o += char(std::tolower((unsigned char)c));
    return o;
}

// GTK key name -> display glyph. Single alpha keys uppercase; named keys map to a
// glyph where one reads better, otherwise the name is prettified.
std::string map_key(const std::string& key) {
    if (key.empty()) return "";
    static const std::map<std::string, std::string> named = {
        {"comma", ","},     {"period", "."},     {"question", "?"},
        {"slash", "/"},     {"minus", "\u2212"}, {"plus", "+"},
        {"equal", "="},     {"space", "Space"},
        {"Return", "Enter"},{"Escape", "Esc"},
        {"Left", "\u2190"}, {"Right", "\u2192"}, {"Up", "\u2191"}, {"Down", "\u2193"},
        {"Delete", "Del"},  {"BackSpace", "Backspace"},
        {"Page_Up", "Page Up"}, {"Page_Down", "Page Down"},
        {"KP_Add", "Keypad +"}, {"KP_Subtract", "Keypad \u2212"}, {"KP_0", "Keypad 0"},
    };
    auto it = named.find(key);
    if (it != named.end()) return it->second;
    if (key.size() == 1) {
        std::string s = key;
        s[0] = char(std::toupper((unsigned char)s[0]));
        return s;
    }
    std::string s = key;
    for (char& c : s)
        if (c == '_') c = ' ';
    return s;
}

// Split an accel into its modifier flags + bare key name. Shared by
// format_accel and any future consumer so they can't disagree.
struct Parsed { bool ctrl = false, alt = false, shift = false, super = false; std::string key; };

Parsed parse_accel(const std::string& accel) {
    Parsed p;
    std::size_t i = 0;
    while (i < accel.size()) {
        if (accel[i] == '<') {
            std::size_t j = accel.find('>', i);
            if (j == std::string::npos) break;
            const std::string ml = lower(accel.substr(i + 1, j - i - 1));
            if (ml == "ctrl" || ml == "control" || ml == "primary") p.ctrl = true;
            else if (ml == "alt" || ml == "mod1")                   p.alt = true;
            else if (ml == "shift")                                 p.shift = true;
            else if (ml == "super" || ml == "meta" || ml == "mod4") p.super = true;
            i = j + 1;
        } else {
            p.key = accel.substr(i);
            break;
        }
    }
    return p;
}

}  // namespace

std::string format_accel(const std::string& accel) {
    const Parsed p = parse_accel(accel);
    const std::string k = map_key(p.key);
    std::string out;
    auto add = [&](const std::string& s) {
        if (!out.empty()) out += "+";
        out += s;
    };
    if (p.ctrl)  add("Ctrl");
    if (p.alt)   add("Alt");
    if (p.shift) add("Shift");
    if (p.super) add("Super");
    if (!k.empty()) add(k);
    return out;
}

std::string ShortcutSpec::display_keys() const {
    if (!keys.empty()) return keys;
    std::string out;
    for (const auto& a : accels) {
        if (!out.empty()) out += "  /  ";
        out += format_accel(a);
    }
    return out;
}

// ─────────────────────────────────────────────────────────────────────────────
// The registry  (authored section [A-Z] -> row)
// ─────────────────────────────────────────────────────────────────────────────
const std::vector<ShortcutSpec>& shortcut_registry() {
    // Fields: {section, action, accels, keys, description}
    // action non-empty => wired via set_accels_for_action. keys empty => derived.
    static const std::vector<ShortcutSpec> kReg = {
        // ── Build ─────────────────────────────────────────────────────────────
        {"Build", "win.build",        {"<Ctrl><Shift>b"}, "", "Save the project's files and run its build.sh"},
        {"Build", "win.next-problem", {"F8"},             "", "Next error or warning"},
        {"Build", "win.prev-problem", {"<Shift>F8"},      "", "Previous error or warning"},
        {"Build", "win.next-fault",   {"<Ctrl>F8"},       "", "Next error in this file, as marked while typing"},
        {"Build", "win.prev-fault",   {"<Ctrl><Shift>F8"}, "", "Previous error in this file"},
        {"Build", "win.show-build",   {"<Ctrl><Shift>m"}, "", "Show or hide the build panel"},

        // ── Compare ───────────────────────────────────────────────────────────
        {"Compare", "", {}, "Alt+\u2193  /  Alt+\u2191", "In a comparison: the next change, the previous one"},
        {"Compare", "", {}, "Enter", "In a comparison: go to this line in the text"},
        {"Compare", "", {}, "Esc",   "In a comparison: back to the text"},

        // ── Debug ─────────────────────────────────────────────────────────────
        {"Debug", "win.debug",       {"F5"},         "", "Start the program in gdb; then, let it go on"},
        {"Debug", "win.debug-stop",  {"<Shift>F5"},  "", "End the program"},
        {"Debug", "win.debug-pause", {"F6"},         "", "Pause it, wherever it is"},
        {"Debug", "win.debug-over",  {"F10"},        "", "To the next line (while nothing is debugged: the menu)"},
        {"Debug", "win.debug-into",  {"F11"},        "", "Into the function that is called here"},
        {"Debug", "win.debug-out",   {"<Shift>F11"}, "", "To where this function returns"},
        {"Debug", "win.breakpoint",  {"<Ctrl>F9"},   "Ctrl+F9  /  a click left of the numbers", "Stop at this line, or not any more"},

        // ── Edit ──────────────────────────────────────────────────────────────
        // Doc-only ON PURPOSE: the text view has these keys itself, and an
        // accelerator would take them from every other text box.
        {"Edit", "", {}, "Ctrl+Z", "Undo typing. In the folder tree: undo a rename, a move to Trash, a palette"},
        {"Edit", "", {}, "Ctrl+Shift+Z  /  Ctrl+Y", "Redo"},
        {"Edit", "win.comment",        {"<Ctrl>slash", "<Ctrl>KP_Divide"}, "Ctrl+/", "Comment the lines, or uncomment them"},
        {"Edit", "win.duplicate-down", {"<Shift><Alt>Down"}, "", "Duplicate the lines, and go to the lower ones"},
        {"Edit", "win.duplicate-up",   {"<Shift><Alt>Up"},   "", "Duplicate the lines, and stay on the upper ones"},
        {"Edit", "", {}, "Alt+\u2191  /  Alt+\u2193", "Move the lines"},
        {"Edit", "win.complete", {"<Ctrl>space"}, "", "Suggest what could be written here (C, C++, Go, Python, shell)"},
        {"Edit", "", {}, "Tab", "In the suggestions: take the marked one, or else the first. Enter only takes a marked one"},
        {"Edit", "", {}, "F2", "Rename the name at the caret, everywhere in the project (C, C++, Go, Python, shell)"},
        {"Edit", "win.format", {"<Ctrl><Shift>i", "<Shift><Alt>f"}, "", "Format the file, with its language's own tool"},

        // ── File ──────────────────────────────────────────────────────────────
        {"File", "win.new",     {"<Ctrl>n"},        "", "New file"},
        {"File", "win.open",    {"<Ctrl>o"},        "", "Open a file"},
        {"File", "win.save",    {"<Ctrl>s"},        "", "Save"},
        {"File", "win.save-as", {"<Ctrl><Shift>s"}, "", "Save as"},
        {"File", "win.close",   {"<Ctrl>w"},        "", "Close the tab (the window stays)"},
        {"File", "win.quick-open", {"<Ctrl>p"},     "", "Go to a file: part of its name, or name:line"},

        // ── Find ──────────────────────────────────────────────────────────────
        {"Find", "win.find",      {"<Ctrl>f"},   "", "Find in this file"},
        {"Find", "win.replace",   {"<Ctrl>h"},   "", "Find and replace in this file"},
        {"Find", "win.go-to-line", {"<Ctrl>g"},  "", "Go to a line, or line:column"},
        {"Find", "win.go-back",    {"<Alt>Left"},  "", "Back to where you jumped from"},
        {"Find", "win.go-forward", {"<Alt>Right"}, "", "Forward again"},
        {"Find", "win.definition", {"F12"}, "F12  /  Ctrl+click", "Go to where this name is defined; there, to where it is declared"},
        {"Find", "win.uses",       {"<Shift>F12"}, "", "Find where this name is used, in the whole project"},
        {"Find", "win.explain",    {"<Ctrl>F1"},   "", "What is this? Its type and comment, as when the mouse rests on it"},
        {"Find", "win.find-next", {"F3"},        "", "Next match"},
        {"Find", "win.find-prev", {"<Shift>F3"}, "", "Previous match"},
        {"Find", "", {}, "Ctrl+Enter", "In the \u201cReplace with\u201d box: replace every one in this file"},
        {"Find", "win.search",         {"<Ctrl><Shift>f"}, "", "Find in the folder"},
        {"Find", "win.search-replace", {"<Ctrl><Shift>h"}, "", "Find and replace in the folder"},
        {"Find", "win.next-result",    {"F4"},             "", "Next result in the folder"},
        {"Find", "win.prev-result",    {"<Shift>F4"},      "", "Previous result in the folder"},
        {"Find", "", {}, "Space", "In the results, replacing: tick or untick"},

        // ── Folder ────────────────────────────────────────────────────────────
        {"Folder", "win.open-folder", {"<Ctrl><Shift>o"}, "", "Open a folder"},
        {"Folder", "win.show-tree",   {"F9", "<Ctrl>b"},  "", "Show or hide the folder tree"},
        {"Folder", "win.focus-tree",  {"<Ctrl><Shift>e"}, "", "Go to the folder tree"},
        {"Folder", "win.show-info",   {"<Shift>F9", "<Alt>Return"}, "", "Show or hide the info about the selected file"},
        {"Folder", "", {}, "F2",     "In the tree: rename"},
        {"Folder", "", {}, "Delete", "In the tree: move to the Trash"},
        {"Folder", "", {}, "Shift+F10", "In the tree: the menu (new file, duplicate, ...)"},

        // ── General ───────────────────────────────────────────────────────────
        {"General", "win.shortcuts",     {"<Ctrl>question"}, "",
         "Keyboard shortcuts (this window)"},
        {"General", "win.settings",      {"<Ctrl>comma"}, "", "Settings"},
        {"General", "win.edit-palette",  {"<Ctrl><Alt>p"}, "", "Edit the palette (a copy, if it is one of Naomi's)"},
        {"General", "win.about",         {"F1"}, "", "About Naomi"},
        {"General", "win.quit",          {"<Ctrl>q"}, "", "Quit"},

        // ── Preview ───────────────────────────────────────────────────────────
        {"Preview", "win.show-preview", {"<Ctrl><Shift>v"}, "", "Show or hide the page beside the text (Markdown, HTML, SVG)"},

        // ── Project ───────────────────────────────────────────────────────────
        {"Project", "win.new-project",  {"<Ctrl><Shift>n"}, "", "New project: its folder, then where to keep its file"},
        {"Project", "win.open-project", {"<Ctrl><Alt>o"},   "", "Open a project"},

        // ── Tabs ──────────────────────────────────────────────────────────────
        {"Tabs", "win.next-tab", {"<Ctrl>Tab", "<Ctrl>Page_Down"}, "", "Next tab"},
        {"Tabs", "win.prev-tab", {"<Ctrl><Shift>Tab", "<Ctrl>Page_Up"}, "", "Previous tab"},
        {"Tabs", "win.reopen",   {"<Ctrl><Shift>t"}, "", "Reopen the last closed tab"},

        // ── Terminal ──────────────────────────────────────────────────────────
        {"Terminal", "win.terminal", {"<Ctrl>grave", "<Ctrl>dead_grave"}, "Ctrl+`", "Go to the terminal; from it, hide it"},
        {"Terminal", "", {}, "Ctrl+Shift+C  /  Ctrl+Shift+V", "In the terminal: copy, paste"},

        // ── View ──────────────────────────────────────────────────────────────
        {"View", "win.wrap",       {"<Alt>z"}, "", "Wrap long lines at the window's edge, or let them run on"},
        {"View", "win.zoom-in",    {"<Ctrl>plus", "<Ctrl>equal", "<Ctrl>KP_Add"}, "Ctrl++  /  Ctrl+wheel up", "Bigger text"},
        {"View", "win.zoom-out",   {"<Ctrl>minus", "<Ctrl>KP_Subtract"}, "Ctrl+\u2212  /  Ctrl+wheel down", "Smaller text"},
        {"View", "win.zoom-reset", {"<Ctrl>0", "<Ctrl>KP_0"}, "Ctrl+0", "The font's own size again"},
        {"View", "win.language",   {"<Ctrl><Shift>l"}, "", "Colour this file as another language"},
    };
    return kReg;
}

// ─────────────────────────────────────────────────────────────────────────────
// Collision detection
// ─────────────────────────────────────────────────────────────────────────────
std::vector<std::string> find_accel_collisions() {
    std::map<std::string, std::pair<int, bool>> seen;  // accel -> {count, any_action}
    for (const auto& s : shortcut_registry())
        for (const auto& a : s.accels) {
            auto& e = seen[a];
            e.first += 1;
            if (!s.action.empty()) e.second = true;
        }
    std::vector<std::string> out;
    for (const auto& [accel, e] : seen)
        if (e.first >= 2 && e.second) out.push_back(accel);  // std::map keeps it sorted+unique
    return out;
}

}  // namespace naomi::core
