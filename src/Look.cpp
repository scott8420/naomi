#include "Look.hpp"
#include "Log.hpp"

#include <gdkmm/display.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/settings.h>
#include <gtkmm/stylecontext.h>
#include <gtkmm/version.h>
#include <pangomm/fontdescription.h>

#include <algorithm>
#include <functional>
#include <string>

namespace naomi::look {

namespace {

using Css = Glib::RefPtr<Gtk::CssProvider>;

// Hands every mistake to `found`. GTK's warnings (old syntax that still works)
// come the same way and only go to the log.
Css provider(std::function<void(int, const std::string&)> found) {
    auto css = Gtk::CssProvider::create();
    css->signal_parsing_error().connect(
        [found](const Glib::RefPtr<const Gtk::CssSection>& sec, const Glib::Error& e) {
            const int line = sec ? static_cast<int>(sec->get_start_location().get_lines()) + 1 : 0;
            if (e.domain() != gtk_css_parser_warning_quark()) { found(line, e.what()); return; }
            if (auto lg = log::get(log::Area::App)) lg->warn("css line {}: {}", line, e.what());
        });
    return css;
}

// The colours sit under the palette file, so a name it leaves out still exists.
Css g_colours, g_palette, g_font;

void swap_in(Css& worn, const Css& next, guint priority) {
    auto display = Gdk::Display::get_default();
    Gtk::StyleContext::add_provider_for_display(display, next, priority);
    if (worn) Gtk::StyleContext::remove_provider_for_display(display, worn);
    worn = next;
}

}  // namespace

void install() {
    auto display = Gdk::Display::get_default();
    if (!display) return;
    auto css = provider([](int line, const std::string& what) {
        if (auto lg = log::get(log::Area::App)) lg->error("naomi.css:{}: {}", line, what);
    });
    css->load_from_resource("/io/github/scott8420/Naomi/naomi.css");
    Gtk::StyleContext::add_provider_for_display(display, css, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

std::optional<core::Trouble> wear(const core::Palette& p, const Source& source) {
    if (!Gdk::Display::get_default()) return std::nullopt;
    std::optional<core::Trouble> first;
    const auto note = [&first](int line, const std::string& what) {
        if (!first) first = core::Trouble{line, what};
    };
    auto palette = provider(note);
    if (source.file.empty()) palette->load_from_resource(source.resource);
    else palette->load_from_path(source.file);
    if (first) return first;

    auto colours = provider(note);
    colours->load_from_data(core::palette_defines(p));
    if (first) return first;

    if (auto settings = Gtk::Settings::get_default()) {
#if GTKMM_CHECK_VERSION(4, 20, 0)
        settings->property_gtk_interface_color_scheme() = p.light() ? Gtk::InterfaceColorScheme::LIGHT : Gtk::InterfaceColorScheme::DARK;
#else   // the older setting; a newer GTK says so in the terminal each time it is used
        settings->property_gtk_application_prefer_dark_theme() = !p.light();
#endif
    }
    swap_in(g_colours, colours, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    swap_in(g_palette, palette, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);   // over naomi.css
    return std::nullopt;
}

void font(const std::string& name, int zoom) {
    auto display = Gdk::Display::get_default();
    if (!display) return;
    std::string rule;
    const auto size = [zoom](double whole) {   // never in the user's locale: CSS wants a point
        const int tenths = std::max(10, static_cast<int>(whole * zoom / 10 + 0.5));
        return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10);
    };
    if (name.empty() && zoom != 100) rule = "font-size: " + size(11) + "pt; ";   // 11: naomi.css
    if (!name.empty()) {
        const Pango::FontDescription d(name);
        std::string family;
        for (const char c : std::string(d.get_family())) {
            if (c == '"' || c == '\\') family += '\\';
            if (static_cast<unsigned char>(c) >= 0x20) family += c;
        }
        if (!family.empty()) rule += "font-family: \"" + family + "\", monospace; ";
        if (d.get_size() > 0) rule += "font-size: " + size(static_cast<double>(d.get_size()) / PANGO_SCALE) + (d.get_size_is_absolute() ? "px; " : "pt; ");
        if (pango_font_description_get_set_fields(d.gobj()) & PANGO_FONT_MASK_WEIGHT)
            rule += "font-weight: " + std::to_string(std::clamp(static_cast<int>(d.get_weight()), 1, 1000)) + "; ";
        if (d.get_style() != Pango::Style::NORMAL) rule += "font-style: italic; ";
    }
    auto css = provider([&name](int, const std::string& what) {
        if (auto lg = log::get(log::Area::App)) lg->error("font '{}': {}", name, what);
    });
    css->load_from_data("window.look textview.code { " + rule + "}");
    swap_in(g_font, css, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 2);
}

}  // namespace naomi::look
