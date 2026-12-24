#pragma once
#include <gtkmm/application.h>

// App -- the Gtk::Application. Thin: logging, the command line, one window.
//
// One Naomi, one window. A second `naomi FILE` hands its file to the running
// one over D-Bus (GApplication does that) and exits.
namespace naomi {

class Shell;

class App : public Gtk::Application {
public:
    static Glib::RefPtr<App> create();

    // run(), with the file names on the command line made absolute first
    // (core::absolute_args says why).
    int run_with(int argc, char** argv);

protected:
    App();
    void on_activate() override;
    void on_open(const type_vec_files& files, const Glib::ustring& hint) override;
    void on_startup() override;   // accelerators, driven from core::shortcut_registry()

private:
    Shell& ensure_shell();        // built on first need, then reused

    Shell* m_shell = nullptr;     // lives as long as the application
};

}  // namespace naomi
