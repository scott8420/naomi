#include "Look.hpp"
#include "Log.hpp"

#include <gdkmm/display.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/settings.h>
#include <gtkmm/stylecontext.h>

namespace naomi::look {

void install() {
    if (auto settings = Gtk::Settings::get_default())
        settings->property_gtk_application_prefer_dark_theme() = true;
    auto display = Gdk::Display::get_default();
    if (!display) return;
    auto css = Gtk::CssProvider::create();
    css->signal_parsing_error().connect(
        [](const Glib::RefPtr<const Gtk::CssSection>& sec, const Glib::Error& e) {
            if (auto lg = log::get(log::Area::App))
                lg->warn("naomi.css:{}: {}", sec ? sec->get_start_location().get_lines() + 1 : 0, e.what());
        });
    css->load_from_resource("/io/github/scott8420/Naomi/naomi.css");
    Gtk::StyleContext::add_provider_for_display(display, css, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

}  // namespace naomi::look
