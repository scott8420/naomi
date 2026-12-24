#include "Look.hpp"
#include "Log.hpp"

#include <gdkmm/display.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/settings.h>
#include <gtkmm/stylecontext.h>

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
Css g_colours, g_palette;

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

    if (auto settings = Gtk::Settings::get_default())
        settings->property_gtk_application_prefer_dark_theme() = !p.light();
    swap_in(g_colours, colours, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    swap_in(g_palette, palette, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);   // over naomi.css
    return std::nullopt;
}

}  // namespace naomi::look
