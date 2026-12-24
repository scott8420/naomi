#pragma once
#include "core/About.hpp"
#include "widgets/Widgets.hpp"

#include <gtkmm/window.h>

#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// AboutWindow -- three pages: About (which Naomi this is, where its code lives,
// what it runs on, ready to copy into a report), Built With, and License. The
// words are core/About's; the licence is the repository's own LICENSE, packed in.
//
// Not Gtk::AboutDialog: it wears the desktop's look, not the palette. Built once
// and hidden on close (CANON: "Lifetime shape is design").
// See docs/resources-and-dialog-lifetime.md.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class AboutWindow : public Gtk::Window {
public:
    AboutWindow(Gtk::Window& parent, const core::Versions& versions);
    ~AboutWindow() override;

    void open();                                    // from the first page, as if new

private:
    void build_about();
    void build_libraries();
    void build_licence();
    Gtk::Box& page(const std::string& id, const std::string& title);   // one that scrolls
    Gtk::Box& card(Gtk::Box& page, const std::string& title);          // "" = no heading
    void link(Gtk::Box& card, const std::string& title, const std::string& below,
              const std::string& right, const std::string& site);
    void go_to(const std::string& site);
    void copy();

    core::Versions  m_versions;
    core::Computer  m_computer;
    widgets::Stack  m_pages;
    widgets::Button m_copy;
    widgets::Label  m_trouble;                      // a link that didn't open
};

}  // namespace naomi
