#include "App.hpp"

#include "Log.hpp"
#include "Look.hpp"
#include "Shell.hpp"
#include "core/OpenTarget.hpp"
#include "core/Shortcuts.hpp"

#include <gdkmm/display.h>
#include <gtkmm/icontheme.h>
#include <gtkmm/window.h>

#include <filesystem>
#include <string>
#include <vector>

// From the generated naomi-resources.c.
extern "C" GResource* naomi_resources_get_resource(void);

namespace naomi {

Glib::RefPtr<App> App::create() {
    log::init();   // area loggers up before anything logs
    return Glib::make_refptr_for_instance(new App());
}

namespace {
// A second Naomi hands its files to the first and ends: not one that Naomi is
// debugging (Shell_debug.cpp sets this).
Gio::Application::Flags how_to_run() {
    auto flags = Gio::Application::Flags::HANDLES_OPEN;
    if (g_getenv("NAOMI_OWN_WINDOW")) flags |= Gio::Application::Flags::NON_UNIQUE;
    return flags;
}
}  // namespace

App::App() : Gtk::Application("io.github.scott8420.Naomi", how_to_run()) {
    set_option_context_parameter_string("[FILE[:LINE[:COLUMN]] | FOLDER]...");
    set_option_context_summary("A code editor for GNOME.");
}

int App::run_with(int argc, char** argv) {
    std::error_code ec;
    auto args = core::absolute_args({argv, argv + argc}, std::filesystem::current_path(ec).string());
    std::vector<char*> raw;
    for (auto& a : args) raw.push_back(a.data());
    raw.push_back(nullptr);
    return run(static_cast<int>(args.size()), raw.data());
}

// One list drives the keys and the window that shows them (core/Shortcuts).
void App::on_startup() {
    Gtk::Application::on_startup();
    for (const auto& s : core::shortcut_registry()) {
        if (s.action.empty() || s.accels.empty()) continue;
        set_accels_for_action(s.action, {s.accels.begin(), s.accels.end()});
    }
}

void App::on_activate() {
    ensure_shell().present();
}

void App::on_open(const type_vec_files& files, const Glib::ustring&) {
    std::vector<std::string> paths;
    for (const auto& f : files) paths.push_back(f->get_path().empty() ? std::string(f->get_uri()) : f->get_path());
    auto& shell = ensure_shell();
    shell.present();
    shell.open_from_outside(paths);
}

Shell& App::ensure_shell() {
    if (m_shell) {
        if (!m_shell->get_application()) add_window(*m_shell);
        return *m_shell;
    }
    g_resources_register(naomi_resources_get_resource());
    if (auto display = Gdk::Display::get_default())
        Gtk::IconTheme::get_for_display(display)->add_resource_path("/io/github/scott8420/Naomi/icons");
    Gtk::Window::set_default_icon_name("io.github.scott8420.Naomi");
    look::install();   // before the first window, so it never flashes light

    m_shell = new Shell();
    add_window(*m_shell);
    m_shell->build_ui();
    if (auto lg = log::get(log::Area::App)) lg->info("window built");
    return *m_shell;
}

}  // namespace naomi
