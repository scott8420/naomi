#pragma once
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/About -- what the About window says, in words: what Naomi is built with,
// what it runs on, and the text that goes into a report. AboutWindow shows it.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

inline constexpr const char* kCodeSite   = "https://github.com/scott8420/naomi";
inline constexpr const char* kReportSite = "https://github.com/scott8420/naomi/issues";

struct Versions {                    // of what runs now, where the library can say; "" = unknown
    std::string naomi, gtk, gtkmm, sourceview, webkit, vte, pcre2, spdlog, json;
};
struct Library {
    std::string name, version, does, licence, site;
};
std::vector<Library> built_with(const Versions& v);

struct Fact { std::string name, value; };
struct Computer {
    std::string system;              // "Fedora Linux 45 (Workstation Edition)"
    std::string desktop;             // "GNOME"
    std::string display;             // "Wayland"
};
std::vector<Fact> computer_facts(const Computer& c);          // only those that are known
std::string report_text(const Versions& v, const Computer& c); // a line for each, to paste

std::string system_name(const std::string& os_release);       // the text of /etc/os-release
std::string desktop_name(const std::string& xdg);             // "ubuntu:GNOME" -> "GNOME"
std::string display_name(const std::string& gdk_type);        // "GdkWaylandDisplay" -> "Wayland"
std::string version_text(unsigned major, unsigned minor, unsigned micro);   // "4.14.5"
std::string pcre2_version();
std::string json_version();

// A text broken at 80 columns, one line for each paragraph, so a window can break it.
std::string unwrapped(const std::string& text);
std::string copyright_line(const std::string& licence);       // "© 2026 Scott Combs", from LICENSE; "" = it has none

}  // namespace naomi::core
