#include "core/Palette.hpp"
#include "core/PaletteShelf.hpp"
#include "selftest.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>

#include <unistd.h>

// The palette file: reading it, naming the line of a mistake, the code's
// colours made from it, and the copies "Edit palette" makes.

namespace core = naomi::core;
namespace fs = std::filesystem;

namespace {

std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

void spill(const std::string& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; }

std::string shipped(const std::string& id) {
    return slurp(std::string(NAOMI_SOURCE_DIR) + "/resources/palettes/" + id + ".css");
}

core::Palette dusk() {
    core::Palette p;
    core::parse_palette(shipped("dusk"), nullptr, p);
    return p;
}

// "3: what is wrong", or "ok".
std::string verdict(const std::string& css) {
    const auto base = dusk();
    core::Palette p;
    const auto t = core::parse_palette(css, &base, p);
    return t ? std::to_string(t->line) + ": " + t->what : "ok";
}

void trouble(const std::string& name, const std::string& css, const std::string& starts) {
    const auto got = verdict(css);
    check("palette: " + name, got.starts_with(starts), got);
}

void test_shipped() {
    const auto& all = core::shipped_palettes();
    check("shipped: eleven of them, Dusk first", all.size() == 11 && all.front().id == "dusk");
    check("shipped: the dark ones, then the light",
          std::is_sorted(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.light < b.light; }));
    // Packed in, or choosing it would find nothing.
    const auto packed = slurp(std::string(NAOMI_SOURCE_DIR) + "/resources/naomi.gresource.xml");
    int light = 0;
    for (const auto& item : core::shipped_palettes()) {
        const auto css = shipped(item.id);
        core::Palette p;
        const auto t = core::parse_palette(css, nullptr, p);
        check("shipped/" + item.id + ": reads clean", !t && !css.empty(), t ? t->what : "");
        std::string missing;
        for (const auto& n : core::palette_names()) if (!p.colours.count(n)) missing += n + " ";
        check("shipped/" + item.id + ": has every name", missing.empty(), missing);
        if (!missing.empty()) continue;
        check("shipped/" + item.id + ": is called " + item.title, p.title == item.title, p.title);
        const auto hard = core::palette_hard_to_read(p);
        check("shipped/" + item.id + ": easy to read", hard.empty(), hard.empty() ? "" : hard.front());
        check("shipped/" + item.id + ": is " + (item.light ? "light" : "dark"), p.light() == item.light);
        check("shipped/" + item.id + ": is packed in", packed.find("<file>palettes/" + item.id + ".css</file>") != std::string::npos);
        light += p.light();
    }
    check("shipped: seven dark, four light", light == 4, std::to_string(light) + " light");
}

void test_reading() {
    const auto base = dusk();
    core::Palette p;
    check("palette: three lines are enough",
          !core::parse_palette("@define-color accent #00FF00;\n@define-color code_type\n  #123456 ;\n", &base, p));
    check("palette: takes what it says, in lower case", p.at("accent") == "#00ff00" && p.at("code_type") == "#123456");
    check("palette: the rest is the default's", p.at("ground") == base.at("ground") && p.colours.size() == core::palette_names().size());
    check("palette: an empty file is the default", verdict("") == "ok");
    core::parse_palette("@define-color menu #111111; @define-color menu #222222;", &base, p);
    check("palette: said twice, the last one counts (as in GTK)", p.at("menu") == "#222222", p.at("menu"));
    core::parse_palette("/* @define-color menu #111111; */ .a { content: \"@define-color menu\"; }", &base, p);
    check("palette: comments and strings are not colours", p.at("menu") == base.at("menu"));
    core::parse_palette("/* Naomi palette: Mint */\n", &base, p);
    check("palette: the title, comment on one line", p.title == "Mint", p.title);

    trouble("no semicolon", "\n@define-color ground #111111\n@define-color menu #222222;\n", "2: “ground” has no semicolon");
    trouble("no semicolon before a rule", "@define-color ground #111111\n.a { color: red; }\n", "1: “ground” has no semicolon");
    trouble("no semicolon at the end of the file", "@define-color ground #111111", "1: “ground” has no semicolon");
    trouble("a colour by name", "\n\n@define-color ground red;\n", "3: “ground” needs a colour like #3a1d6e, not “red”");
    trouble("a digit short", "@define-color ground #12345;", "1: “ground” needs a colour");
    trouble("not hex", "@define-color ground #12345g;", "1: “ground” needs a colour");
    trouble("no colour at all", "@define-color ground;", "1: “ground” needs a colour like #3a1d6e.");
    trouble("nothing at all", "@define-color ;", "1: @define-color needs a name");
    trouble("cut off mid-word", "@define-color", "1: @define-color needs a name");
    trouble("a slip in a name", "/* a\nb */\n@define-color code_keywrod #ffffff;", "3: Naomi has no colour called “code_keywrod”. Did you mean “code_keyword”?");
    trouble("a slip in a short name", "@define-color acent #ffffff;", "1: Naomi has no colour called “acent”. Did you mean “accent”?");
    trouble("a code_ name we don't have", "@define-color code_zebra #ffffff;", "1: Naomi has no colour called “code_zebra”.");
    trouble("an open comment", "@define-color menu #222222;\n/* oops\n@define-color ground #111111;\n", "2: a comment starts here");
    trouble("your own name", "@define-color mint alpha(#ffffff, 0.5);\n.a { color: @mint; }", "ok");
    trouble("your own name, close to ours but used", "@define-color grounds #ffffff;\n.a { color: @grounds; }", "ok");
    trouble("your own name, used by another", "@define-color grounds #ffffff;\n@define-color mint alpha(@grounds, 0.5);", "ok");
    trouble("a theme's name", "@define-color theme_selected_bg_color #ffffff;", "ok");

    core::Palette kept = base;
    core::parse_palette("@define-color menu #222222; @define-color ground red;", &base, kept);
    check("palette: a bad file changes nothing", kept.colours == base.colours);

    // Half a file is what a watch can see. Every cut must be survived.
    const auto whole = shipped("dusk");
    for (std::size_t n = 0; n <= whole.size(); ++n) core::parse_palette(whole.substr(0, n), &base, p);
    check("palette: any part of a file is read without harm", true, std::to_string(whole.size()) + " cuts");
}

void test_scheme() {
    const auto p = dusk();
    const auto xml = core::palette_scheme(p, "naomi-7");
    const auto has = [&](const std::string& s) { return xml.find(s) != std::string::npos; };
    check("scheme: carries the id it was given", has("<style-scheme id='naomi-7'"));
    check("scheme: keywords", has("<style name='def:keyword' foreground='#ff6fb5' bold='true'/>"));
    check("scheme: the solid ground", has("<style name='text' foreground='#ece7fa' background='#1b1530'/>"));
    check("scheme: says dark", has("<property name='variant'>dark<"));
    std::string unused;
    for (const auto& n : core::palette_names())
        if (n.starts_with("code_") && !has(p.at(n))) unused += n + " ";
    check("scheme: every code_ colour is used", unused.empty(), unused);

    core::Palette m;
    core::parse_palette(shipped("morning"), nullptr, m);
    check("scheme: a light palette says light", core::palette_scheme(m, "x").find("'variant'>light<") != std::string::npos);

    core::Palette back;
    check("defines: GTK gets every name, and they read back the same",
          !core::parse_palette(core::palette_defines(p), nullptr, back) && back.colours == p.colours);
}

void test_contrast() {
    check("contrast: black on white is 21", core::contrast("#000000", "#ffffff") > 20.99);
    check("contrast: a colour on itself is 1", core::contrast("#3a1d6e", "#3a1d6e") == 1.0);
    const double grey = core::contrast("#777777", "#ffffff");
    check("contrast: the known grey, 4.48", grey > 4.47 && grey < 4.49, std::to_string(grey));
    auto p = dusk();
    p.colours["code_type"] = "#30264f";
    const auto hard = core::palette_hard_to_read(p);
    check("contrast: a dark word on a dark ground is named",
          !hard.empty() && hard.front().find("code_type") != std::string::npos, hard.empty() ? "" : hard.front());
}

void test_shelf() {
    const std::string root = (fs::temp_directory_path() / ("naomi_selftest_shelf_" + std::to_string(::getpid()))).string();
    const std::string dir = root + "/palettes";
    fs::remove_all(root);
    const core::ShelfItem dusk_item{"dusk", "Dusk"};
    const auto css = shipped("dusk");
    std::string why;

    check("shelf: no folder, no palettes", core::my_palettes(dir).empty());
    const auto first = core::copy_palette(dir, dusk_item, css, why);
    check("copy: makes the folder and the file", first == "my-dusk.css" && fs::exists(dir + "/my-dusk.css"), first + why);
    check("copy: is called My Dusk", core::palette_title(slurp(dir + "/my-dusk.css")) == "My Dusk");
    core::Palette p;
    check("copy: same colours", !core::parse_palette(slurp(dir + "/my-dusk.css"), nullptr, p) && p.colours == dusk().colours);
    check("copy: an untouched copy is used again", core::copy_palette(dir, dusk_item, css, why) == "my-dusk.css");

    const std::string edited = "/* Naomi palette: My Dusk */\n@define-color ground #000000;\n";
    spill(dir + "/my-dusk.css", edited);
    const auto second = core::copy_palette(dir, dusk_item, css, why);
    check("copy: never over one you changed", second == "my-dusk-2.css" && slurp(dir + "/my-dusk.css") == edited, second);
    check("copy: the second is called My Dusk 2", core::palette_title(slurp(dir + "/" + second)) == "My Dusk 2");
    fs::remove(dir + "/my-dusk-2.css");
    fs::create_symlink(root + "/elsewhere.css", dir + "/my-dusk-2.css");
    check("copy: never through a link that leads nowhere",
          core::copy_palette(dir, dusk_item, css, why) == "my-dusk-3.css" && !fs::exists(root + "/elsewhere.css"));

    spill(dir + "/plain.css", "@define-color ground #000000;\n");
    spill(dir + "/twin.css", edited);
    spill(dir + "/notes.txt", "x");
    spill(dir + "/.hidden.css", "x");
    fs::create_directory(dir + "/folder.css");
    std::string seen;
    for (const auto& i : core::my_palettes(dir)) seen += i.title + "|";
    check("shelf: titles, file names when there is none, twins told apart",
          seen == "My Dusk  (my-dusk.css)|My Dusk  (twin.css)|My Dusk 3|plain|", seen);

    check("shelf: an id is a file name, not a path",
          core::my_palette_file(dir, "../x.css").empty() && core::my_palette_file(dir, "/etc/x.css").empty() &&
          core::my_palette_file(dir, "dusk").empty() && core::my_palette_file(dir, "").empty());
    spill(root + "/file", "x");
    why.clear();
    check("copy: says why it can't", core::copy_palette(root + "/file/p", dusk_item, css, why).empty() && !why.empty(), why);
    fs::remove_all(root);
}

// The names in naomi.css and the names a palette sets are one list.
void test_skin() {
    const auto css = slurp(std::string(NAOMI_SOURCE_DIR) + "/resources/naomi.css");
    const std::set<std::string> known(core::palette_names().begin(), core::palette_names().end());
    std::string strange, unused;
    std::set<std::string> used;
    for (std::size_t i = css.find('@'); i != std::string::npos; i = css.find('@', i + 1)) {
        const auto end = css.find_first_not_of("abcdefghijklmnopqrstuvwxyz_", i + 1);
        const auto name = css.substr(i + 1, end - i - 1);
        used.insert(name);
        if (!known.count(name)) strange += name + " ";
    }
    for (const auto& n : known) if (!n.starts_with("code_") && !used.count(n)) unused += n + " ";
    check("skin: only names a palette sets", strange.empty(), strange);
    check("skin: every window colour is used", unused.empty(), unused);
    check("skin: no colour written out", css.find('#') == std::string::npos && css.find("rgb") == std::string::npos);
}

}  // namespace

void test_palette() {
    test_shipped();
    test_reading();
    test_scheme();
    test_contrast();
    test_shelf();
    test_skin();
}
