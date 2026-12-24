#pragma once
#include <map>
#include <optional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Palette -- one CSS file colours everything (docs/the-palette.md).
//
// GTK reads a palette as CSS and paints the window. GtkSourceView can't read
// CSS, so this reads the same `@define-color` lines and writes the style scheme
// the code is painted with. No GTK here: tests/test_palette.cpp has all of it.
//
// It checks only what GTK would let pass in silence or explain badly: a missing
// semicolon, a colour that isn't #rrggbb, a misspelt name, an open comment.
// Mistakes in ordinary rules are GTK's to find (Look.cpp).
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

struct Trouble {
    int         line = 0;   // 1-based; 0 = the file as a whole
    std::string what;       // a sentence
};

struct Palette {
    std::string                        title;     // from the "Naomi palette: Dusk" comment, or ""
    std::map<std::string, std::string> colours;   // name -> "#rrggbb"; after a parse, every name is here

    const std::string& at(const std::string& name) const { return colours.at(name); }
    bool light() const;     // light window, dark text
};

// Every name a palette can set, in the order the shipped files list them.
const std::vector<std::string>& palette_names();

// Names the file leaves out come from `base` (the default palette). With no
// base they stay missing. On trouble `out` is untouched.
std::optional<Trouble> parse_palette(const std::string& css, const Palette* base, Palette& out);

// The title alone; "" if the file doesn't give one.
std::string palette_title(const std::string& css);

// All the names as @define-color lines, for GTK to fall back on.
std::string palette_defines(const Palette& p);

// A GtkSourceView style scheme (XML). The id must be new for each reload:
// GtkSourceView caches by id and would show the old colours.
std::string palette_scheme(const Palette& p, const std::string& id);

// The names for the preview's page: ":root { --code-ground: #1b1530; ... }".
std::string palette_page(const Palette& p);

// WCAG contrast of two #rrggbb colours, 1 to 21.
double contrast(const std::string& a, const std::string& b);

// Text that is hard to read on its ground: 4.5:1 wanted, 3:1 for comments and
// line numbers. One sentence each; empty is good.
std::vector<std::string> palette_hard_to_read(const Palette& p);

}  // namespace naomi::core
