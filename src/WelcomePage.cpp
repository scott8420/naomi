#include "WelcomePage.hpp"

#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <filesystem>

namespace naomi {

WelcomePage::WelcomePage(std::string_view name, Texts t)
    : widgets::Box(name, Gtk::Orientation::VERTICAL, 0),
      m_scroller("shell.welcome.scroller"),
      m_column("shell.welcome.column", Gtk::Orientation::VERTICAL, 12),
      m_recent_title("shell.welcome.recent_title", t.recent),
      m_recent_list("shell.welcome.recent_list", Gtk::Orientation::VERTICAL, 4),
      m_new("shell.welcome.new"),
      m_open("shell.welcome.open"),
      m_open_folder("shell.welcome.open_folder"),
      m_new_project("shell.welcome.new_project"),
      m_open_project("shell.welcome.open_project") {
    set_hexpand(true);
    set_vexpand(true);

    m_column.set_halign(Gtk::Align::CENTER);
    m_column.set_valign(Gtk::Align::CENTER);
    m_column.set_size_request(360, -1);
    m_column.set_vexpand(true);

    // The logo is symbolic, so it takes the theme's foreground (light or dark).
    auto logo = Gtk::make_managed<Gtk::Image>();
    logo->set_from_icon_name(t.icon);
    logo->set_pixel_size(96);
    logo->add_css_class("hero-title");
    logo->set_margin_bottom(4);
    m_column.append(*logo);

    auto heading = Gtk::make_managed<Gtk::Label>(t.heading);
    heading->add_css_class("hero-title");
    m_column.append(*heading);
    auto line = Gtk::make_managed<Gtk::Label>(t.line);
    line->add_css_class("hero-sub");
    line->set_wrap(true);
    line->set_justify(Gtk::Justification::CENTER);
    line->set_margin_bottom(8);
    m_column.append(*line);

    auto buttons = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    buttons->set_halign(Gtk::Align::CENTER);
    buttons->set_homogeneous(true);
    m_new.set_label(t.new_verb);
    m_new.add_css_class("act");
    m_new.signal_clicked().connect([this] { if (on_new) on_new(); });
    m_open.set_label("Open…");
    m_open.add_css_class("ghost");
    m_open.signal_clicked().connect([this] { if (on_open) on_open(); });
    m_open_folder.set_label("Open Folder…");
    m_open_folder.add_css_class("ghost");
    m_open_folder.signal_clicked().connect([this] { if (on_open_folder) on_open_folder(); });
    buttons->append(m_new);
    buttons->append(m_open);
    buttons->append(m_open_folder);
    m_column.append(*buttons);

    auto projects = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    projects->set_halign(Gtk::Align::CENTER);
    projects->set_homogeneous(true);
    m_new_project.set_label("New Project…");
    m_new_project.add_css_class("ghost");
    m_new_project.signal_clicked().connect([this] { if (on_new_project) on_new_project(); });
    m_open_project.set_label("Open Project…");
    m_open_project.add_css_class("ghost");
    m_open_project.signal_clicked().connect([this] { if (on_open_project) on_open_project(); });
    projects->append(m_new_project);
    projects->append(m_open_project);
    m_column.append(*projects);

    m_recent_title.add_css_class("section");
    m_recent_title.set_xalign(0.0f);
    m_recent_title.set_margin_top(16);
    m_column.append(m_recent_title);
    m_column.append(m_recent_list);

    // Its height is the window's, however long the list: or it would make the window taller.
    m_scroller.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_scroller.set_vexpand(true);
    m_scroller.set_child(m_column);
    append(m_scroller);
    set_recents({}, {});
}

void WelcomePage::set_recents(const std::vector<std::string>& paths, const std::vector<std::string>& labels) {
    while (auto* c = m_recent_list.get_first_child()) m_recent_list.remove(*c);
    for (std::size_t i = 0; i < paths.size() && i < labels.size(); ++i) {
        const std::string path = paths[i];
        auto row = Gtk::make_managed<Gtk::Button>();
        row->add_css_class("recent");
        auto box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 0);
        auto name = Gtk::make_managed<Gtk::Label>(labels[i]);
        name->set_xalign(0.0f);
        name->set_ellipsize(Pango::EllipsizeMode::END);
        auto where = Gtk::make_managed<Gtk::Label>(std::filesystem::path(path).parent_path().string());
        where->set_xalign(0.0f);
        where->set_ellipsize(Pango::EllipsizeMode::START);
        where->set_max_width_chars(44);   // a long path ellipsizes, never widens the window
        name->set_max_width_chars(44);
        where->add_css_class("dim");
        where->add_css_class("caption");
        box->append(*name);
        box->append(*where);
        row->set_child(*box);
        row->set_tooltip_text(path);
        row->signal_clicked().connect([this, path] { if (on_recent) on_recent(path); });
        m_recent_list.append(*row);
    }
    m_recent_title.set_visible(!paths.empty());
    m_recent_list.set_visible(!paths.empty());
}

void WelcomePage::focus_first() {
    m_new.grab_focus();
}

}  // namespace naomi
