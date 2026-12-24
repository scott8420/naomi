#include "core/About.hpp"

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

#include "json.hpp"

#include <sstream>

namespace naomi::core {

std::vector<Library> built_with(const Versions& v) {
    return {
        {"GTK", v.gtk, "The windows and everything in them", "LGPL 2.1+", "https://www.gtk.org"},
        {"gtkmm", v.gtkmm, "GTK for C++", "LGPL 2.1+", "https://gtkmm.gnome.org"},
        {"GtkSourceView", v.sourceview, "The code and its colours", "LGPL 2.1+", "https://gitlab.gnome.org/GNOME/gtksourceview"},
        {"WebKitGTK", v.webkit, "The preview", "LGPL 2.1+, BSD", "https://webkitgtk.org"},
        {"VTE", v.vte, "The terminal", "LGPL 3+", "https://gitlab.gnome.org/GNOME/vte"},
        {"MD4C", "", "Reads Markdown", "MIT", "https://github.com/mity/md4c"},
        {"PCRE2", v.pcre2, "Finds text", "BSD", "https://www.pcre.org"},
        {"JSON for Modern C++", v.json, "Settings and the session", "MIT", "https://github.com/nlohmann/json"},
        {"spdlog", v.spdlog, "The log", "MIT", "https://github.com/gabime/spdlog"},
    };
}

std::vector<Fact> computer_facts(const Computer& c) {
    std::vector<Fact> out;
    if (!c.system.empty()) out.push_back({"System", c.system});
    std::string desktop = c.desktop;
    if (!c.display.empty()) desktop += desktop.empty() ? c.display : " on " + c.display;
    if (!desktop.empty()) out.push_back({"Desktop", desktop});
    return out;
}

std::string report_text(const Versions& v, const Computer& c) {
    std::string out = "Naomi " + v.naomi + "\n";
    for (const auto& f : computer_facts(c)) out += f.name + ": " + f.value + "\n";
    for (const auto& l : built_with(v))
        if (!l.version.empty()) out += l.name + " " + l.version + "\n";
    return out;
}

// NAME="value", 'value' or value, as a shell would read it.
std::string system_name(const std::string& os_release) {
    std::string name, pretty, line;
    std::istringstream in(os_release);
    while (std::getline(in, line)) {
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const auto key = line.substr(0, eq);
        if (key != "NAME" && key != "PRETTY_NAME") continue;
        auto raw = line.substr(eq + 1);
        while (!raw.empty() && (raw.back() == '\r' || raw.back() == ' ')) raw.pop_back();
        const char quote = !raw.empty() && (raw[0] == '"' || raw[0] == '\'') ? raw[0] : '\0';
        std::string value;
        for (std::size_t i = quote ? 1 : 0; i < raw.size() && (!quote || raw[i] != quote); ++i) {
            if (raw[i] == '\\' && quote != '\'' && i + 1 < raw.size()) ++i;
            value += raw[i];
        }
        (key == "NAME" ? name : pretty) = value;
    }
    return pretty.empty() ? name : pretty;
}

std::string desktop_name(const std::string& xdg) {
    const auto colon = xdg.rfind(':');
    return colon == std::string::npos ? xdg : xdg.substr(colon + 1);
}

std::string display_name(const std::string& gdk_type) {
    if (gdk_type == "GdkWaylandDisplay") return "Wayland";
    if (gdk_type == "GdkX11Display") return "X11";
    return "";
}

std::string version_text(unsigned major, unsigned minor, unsigned micro) {
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(micro);
}

std::string json_version() {
    return version_text(NLOHMANN_JSON_VERSION_MAJOR, NLOHMANN_JSON_VERSION_MINOR, NLOHMANN_JSON_VERSION_PATCH);
}

std::string pcre2_version() {
    char text[64] = "";
    if (pcre2_config(PCRE2_CONFIG_VERSION, nullptr) > static_cast<int>(sizeof text)) return "";
    pcre2_config(PCRE2_CONFIG_VERSION, text);
    const std::string all(text);              // "10.42 2022-12-11"
    return all.substr(0, all.find(' '));
}

std::string unwrapped(const std::string& text) {
    std::string out, line;
    std::istringstream in(text);
    bool gap = false;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) { gap = true; continue; }
        if (!out.empty()) out += gap ? "\n\n" : " ";
        out += line;
        gap = false;
    }
    return out;
}

std::string copyright_line(const std::string& licence) {
    static const std::string kStart = "Copyright (c) ";
    const auto at = licence.find(kStart);
    if (at == std::string::npos) return "";
    const auto from = at + kStart.size();
    return "\u00a9 " + licence.substr(from, licence.find_first_of("\r\n", from) - from);
}

}  // namespace naomi::core
