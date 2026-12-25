#include "core/About.hpp"
#include "selftest.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <string>

// What the About window says: which system this is, what goes into a report, and
// the licence as LICENSE has it.

namespace core = naomi::core;

namespace {

std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

std::string without_blanks(std::string s) {
    std::erase_if(s, [](unsigned char c) { return std::isspace(c); });
    return s;
}

}  // namespace

void test_about() {
    check("system: Fedora's own words", core::system_name("NAME=\"Fedora Linux\"\nVERSION_ID=45\nPRETTY_NAME=\"Fedora Linux 45 (Workstation Edition)\"\n")
          == "Fedora Linux 45 (Workstation Edition)");
    check("system: no quotes, only a name", core::system_name("# a comment\nNAME=Arch\nID=arch") == "Arch");
    check("system: quotes and backslashes", core::system_name("PRETTY_NAME='It is'\r\n") == "It is" && core::system_name("PRETTY_NAME=\"a \\\"b\\\"\"") == "a \"b\"");
    check("system: cut short, or nothing", core::system_name("PRETTY_NAME=\"abc") == "abc" && core::system_name("PRETTY_NAME=").empty() && core::system_name("").empty());
    check("desktop: the last of the list", core::desktop_name("ubuntu:GNOME") == "GNOME" && core::desktop_name("GNOME") == "GNOME" && core::desktop_name("").empty());
    check("display: the two there are", core::display_name("GdkWaylandDisplay") == "Wayland" && core::display_name("GdkX11Display") == "X11" && core::display_name("Other").empty());

    const auto facts = core::computer_facts({"Fedora Linux 45", "GNOME", "Wayland"});
    check("computer: the desktop and what draws it", facts.size() == 2 && facts[1].value == "GNOME on Wayland");
    check("computer: what isn't known isn't there", core::computer_facts({}).empty() && core::computer_facts({"", "", "X11"}).at(0).value == "X11");

    core::Versions v;
    v.naomi = "0.17.0";
    v.gtk = "4.20.1";
    const auto report = core::report_text(v, {"Fedora Linux 45", "GNOME", "Wayland"});
    check("report: a line for each, unknown ones left out", report == "Naomi 0.17.0\nSystem: Fedora Linux 45\nDesktop: GNOME on Wayland\nGTK 4.20.1\n", report);

    const auto libraries = core::built_with(v);
    check("built with: each has what it does, a licence and a site", std::ranges::all_of(libraries, [](const core::Library& l) {
        return !l.name.empty() && !l.does.empty() && !l.licence.empty() && l.site.starts_with("https://"); }));
    check("versions: PCRE2 and JSON say theirs", core::pcre2_version().starts_with("10.") && core::json_version().starts_with("3."),
          core::pcre2_version() + ", " + core::json_version());

    const auto file = slurp(std::string(NAOMI_SOURCE_DIR) + "/LICENSE");
    const auto shown = core::unwrapped(file);
    check("licence: every word of LICENSE", !file.empty() && without_blanks(shown) == without_blanks(file));
    check("licence: whose it is", core::copyright_line(file) == "\u00a9 2026 Scott Combs" && core::copyright_line("MIT").empty(), core::copyright_line(file));
    check("licence: a line for each paragraph", shown.starts_with("MIT License\n\nCopyright (c) ") && shown.find("a copy of this software") != std::string::npos
          && shown.find("\n\n\n") == std::string::npos);

    // Newer GTK leaves strokes out of a symbolic icon and fills the paths: a stroked N was a bow tie there.
    const auto logo = slurp(std::string(NAOMI_SOURCE_DIR) + "/resources/icons/scalable/apps/naomi-logo-symbolic.svg");
    check("logo: filled shapes only, no strokes", logo.find("<path") != std::string::npos && logo.find("stroke=") == std::string::npos
          && logo.find("fill=\"none\"") == std::string::npos);
}
