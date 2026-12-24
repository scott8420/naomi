#include "AboutWindow.hpp"
#include "Registry.hpp"

#include <gdkmm/clipboard.h>
#include <giomm/resource.h>
#include <glibmm/fileutils.h>
#include <glibmm/miscutils.h>
#include <gtkmm/error.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/shortcut.h>
#include <gtkmm/shortcutaction.h>
#include <gtkmm/shortcutcontroller.h>
#include <gtkmm/shortcuttrigger.h>
#include <gtkmm/stackswitcher.h>
#include <gtkmm/urilauncher.h>

namespace naomi {

namespace {

core::Computer this_computer(const Glib::RefPtr<Gdk::Display>& display) {
    core::Computer c;
    // The second is where the first points, for a system without /etc's.
    for (const char* file : {"/etc/os-release", "/usr/lib/os-release"}) {
        try { c.system = core::system_name(Glib::file_get_contents(file)); } catch (const Glib::Error&) {}
        if (!c.system.empty()) break;
    }
    c.desktop = core::desktop_name(Glib::getenv("XDG_CURRENT_DESKTOP"));
    if (display) c.display = core::display_name(G_OBJECT_TYPE_NAME(display->gobj()));
    return c;
}

std::string licence_file() {
    const auto bytes = Gio::Resource::lookup_data_global("/io/github/scott8420/Naomi/LICENSE");
    gsize size = 0;
    const auto* data = static_cast<const char*>(bytes->get_data(size));
    return std::string(data, size);
}

Gtk::Label* words(const std::string& text, const char* css = nullptr) {
    auto* l = Gtk::make_managed<Gtk::Label>(text);
    l->set_xalign(0.0f);
    l->set_wrap(true);
    if (css) l->add_css_class(css);
    return l;
}

}  // namespace

AboutWindow::AboutWindow(Gtk::Window& parent, const core::Versions& versions)
    : m_versions(versions),
      m_computer(this_computer(parent.get_display())),
      m_pages("shell.about.pages"),
      m_copy("shell.about.copy"),
      m_trouble("shell.about.trouble") {
    set_name("shell.about");
    add_css_class("look");
    registry::add("shell.about", this);
    set_title("About Naomi");
    set_modal(true);
    set_resizable(false);
    set_transient_for(parent);
    set_hide_on_close(true);

    auto esc = Gtk::ShortcutController::create();
    esc->add_shortcut(Gtk::Shortcut::create(Gtk::KeyvalTrigger::create(GDK_KEY_Escape),
                                            Gtk::NamedAction::create("window.close")));
    add_controller(esc);

    auto* header = Gtk::make_managed<Gtk::HeaderBar>();
    auto* tabs = Gtk::make_managed<Gtk::StackSwitcher>();
    tabs->set_stack(m_pages);
    header->set_title_widget(*tabs);
    set_titlebar(*header);

    m_pages.set_transition_type(Gtk::StackTransitionType::CROSSFADE);
    m_pages.set_transition_duration(120);
    m_pages.set_size_request(460, 550);
    build_about();
    build_libraries();
    build_licence();
    set_child(m_pages);
}

AboutWindow::~AboutWindow() { registry::remove(this); }

void AboutWindow::open() {
    if (!get_visible()) {
        m_pages.set_visible_child("about", Gtk::StackTransitionType::NONE);
        m_copy.set_label("Copy");
        m_trouble.set_visible(false);
    }
    present();
}

void AboutWindow::build_about() {
    auto& p = page("about", "About");

    // The app's own icon, from the resources: it is there before any install.
    auto* logo = Gtk::make_managed<Gtk::Image>();
    logo->set_from_icon_name("io.github.scott8420.Naomi");
    logo->set_pixel_size(112);
    p.append(*logo);
    auto* name = Gtk::make_managed<Gtk::Label>("Naomi");
    name->add_css_class("hero-title");
    p.append(*name);
    auto* line = Gtk::make_managed<Gtk::Label>("A code editor for GNOME");
    line->add_css_class("hero-sub");
    p.append(*line);
    auto* version = Gtk::make_managed<Gtk::Label>("Version " + m_versions.naomi);
    version->add_css_class("version");
    version->set_halign(Gtk::Align::CENTER);
    p.append(*version);

    auto& links = card(p, "");
    link(links, "Code", "github.com/scott8420/naomi", "", core::kCodeSite);
    link(links, "Report a Problem", "On GitHub, with the details below", "", core::kReportSite);

    auto& here = card(p, "THIS COMPUTER");
    auto* side = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 12);
    side->add_css_class("facts");
    auto* rows = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 4);
    rows->set_hexpand(true);
    auto facts = core::computer_facts(m_computer);
    facts.push_back({"GTK", m_versions.gtk});
    for (const auto& f : facts) {
        auto* row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
        auto* what = words(f.name, "dim");
        what->set_size_request(64, -1);
        what->set_valign(Gtk::Align::START);
        row->append(*what);
        auto* value = words(f.value);
        value->set_hexpand(true);
        row->append(*value);
        rows->append(*row);
    }
    side->append(*rows);
    m_copy.set_label("Copy");
    m_copy.add_css_class("ghost");
    m_copy.add_css_class("small");
    m_copy.set_valign(Gtk::Align::CENTER);
    m_copy.set_tooltip_text("Copy this and every library's version, to paste into a report");
    m_copy.signal_clicked().connect([this] { copy(); });
    side->append(m_copy);
    here.append(*side);

    auto* whose = Gtk::make_managed<Gtk::Label>(core::copyright_line(licence_file()) + "   \u00b7   MIT license");
    whose->add_css_class("dim");
    whose->add_css_class("caption");
    whose->set_margin_top(16);
    p.append(*whose);

    m_trouble.set_wrap(true);
    m_trouble.set_margin_top(10);
    m_trouble.set_visible(false);
    p.append(m_trouble);
}

void AboutWindow::build_libraries() {
    auto& p = page("libraries", "Built With");
    auto& all = card(p, "");
    for (const auto& l : core::built_with(m_versions))
        link(all, l.version.empty() ? l.name : l.name + " " + l.version, l.does, l.licence, l.site);
}

void AboutWindow::build_licence() {
    auto& p = page("licence", "License");
    auto& c = card(p, "");
    auto* l = words(core::unwrapped(licence_file()));
    l->add_css_class("licence");
    c.append(*l);
}

Gtk::Box& AboutWindow::page(const std::string& id, const std::string& title) {
    auto* box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL);
    box->add_css_class("about");
    auto* scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
    scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    scroll->set_child(*box);
    m_pages.add(*scroll, id, title);
    return *box;
}

Gtk::Box& AboutWindow::card(Gtk::Box& page, const std::string& title) {
    if (!title.empty()) page.append(*words(title, "section"));
    auto* box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL);
    box->add_css_class("card");
    box->set_overflow(Gtk::Overflow::HIDDEN);   // a row lit up keeps the card's round corners
    page.append(*box);
    return *box;
}

void AboutWindow::link(Gtk::Box& card, const std::string& title, const std::string& below,
                       const std::string& right, const std::string& site) {
    auto* row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 12);
    auto* left = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL);
    left->set_hexpand(true);
    left->append(*words(title));
    auto* more = words(below, "dim");
    more->add_css_class("caption");
    left->append(*more);
    row->append(*left);
    if (!right.empty()) {
        auto* r = Gtk::make_managed<Gtk::Label>(right);
        r->add_css_class("dim");
        r->add_css_class("caption");
        row->append(*r);
    }
    auto* arrow = Gtk::make_managed<Gtk::Image>();
    arrow->set_from_icon_name("go-next-symbolic");
    arrow->add_css_class("dim");
    row->append(*arrow);

    auto* button = Gtk::make_managed<Gtk::Button>();
    button->set_child(*row);
    button->add_css_class("link-row");
    button->set_tooltip_text(site);
    button->signal_clicked().connect([this, site] { go_to(site); });
    card.append(*button);
}

void AboutWindow::go_to(const std::string& site) {
    m_trouble.set_visible(false);
    auto launcher = Gtk::UriLauncher::create(site);
    launcher->launch(*this, [this, launcher, site](const Glib::RefPtr<Gio::AsyncResult>& result) {
        std::string why;
        try {
            launcher->launch_finish(result);
            return;
        } catch (const Gtk::DialogError& e) {
            if (e.code() == Gtk::DialogError::DISMISSED) return;
            why = e.what();
        } catch (const Glib::Error& e) { why = e.what(); }
        m_trouble.set_text("Could not open " + site + ": " + why);
        m_trouble.set_visible(true);
        m_pages.set_visible_child("about");         // where it can be read
    });
}

void AboutWindow::copy() {
    get_clipboard()->set_text(core::report_text(m_versions, m_computer));
    m_copy.set_label("Copied");
}

}  // namespace naomi
