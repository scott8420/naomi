#pragma once
#include "core/TextFile.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/EditorConfig -- what a project's .editorconfig files ask of a file
// (editorconfig.org). They are looked for from the file's folder upwards, until
// one says `root = true`; the nearest has the last word.
//
//   while typing   indent_style, indent_size, tab_width
//   on save        trim_trailing_whitespace, insert_final_newline (only `true`
//                  asks for anything)
//   a new file     end_of_line, charset. A file that is there already keeps the
//                  ones it came with: a save never rewrites every line unasked.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

struct EditorRules {
    std::optional<bool> tabs;
    std::optional<int>  indent;        // columns
    std::optional<int>  tab_width;
    bool                trim = false;
    bool                final_newline = false;
    std::optional<Eol>      eol;
    std::optional<Encoding> encoding;
    bool                    bom = false;
    bool operator==(const EditorRules&) const = default;
};

EditorRules editor_rules(const std::string& path);   // reads the disk; "" has none

// How a file is indented, once everybody has been asked.
struct Indent {
    bool tabs = false;
    int  width = 4;        // what the Tab key puts in
    int  tab_width = 4;    // how wide a tab looks
    bool operator==(const Indent&) const = default;
};
// `must_tab`: a Makefile, which spaces would break. `has_tabs`, `spaces`: how its
// text does it already (how many; 0 if none). Without rules that counts, and then what is usual here.
Indent indent_for(const EditorRules& rules, bool must_tab, bool has_tabs, const Indent& usual = {}, int spaces = 0);
Indent usual_indent(const std::optional<std::string>& chosen);   // of the settings: "2", "tab"; nothing, or nonsense: 4 spaces
std::string indent_name(const Indent& i);            // "4 spaces", "Tabs"

// The text as the rules want it saved. `spaces_matter` (a patch, a .csv): untouched.
std::string as_rules_say(const std::string& text, const EditorRules& rules, bool markdown, bool spaces_matter);
Format new_file_format(const EditorRules& rules);

// ── The pure halves (tested on their own) ──────────────────────────────────
struct ConfigFile {
    struct Section { std::string glob; std::vector<std::pair<std::string, std::string>> pairs; };
    bool root = false;
    std::vector<Section> sections;
};
ConfigFile parse_editorconfig(const std::string& text);
// `path` is from the .editorconfig's own folder: "src/main.cpp".
bool glob_matches(const std::string& glob, const std::string& path);

}  // namespace naomi::core
