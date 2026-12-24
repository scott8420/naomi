#include "FolderPane.hpp"

#include "Names.hpp"
#include "core/Files.hpp"

#include <giomm/menu.h>
#include <giomm/simpleactiongroup.h>
#include <glibmm/main.h>
#include <gtkmm/root.h>

#include <algorithm>
#include <filesystem>
#include <utility>

// FolderPane_menu.cpp -- the tree's other half: its right-click menu, and the
// box that asks for a name.

namespace fs = std::filesystem;

namespace naomi {

// ── The menu and the name box ──────────────────────────────────────────────

void FolderPane::build_menu() {
    auto group = Gio::SimpleActionGroup::create();
    const auto add = [&](const char* name, bool needs_item, std::function<void()> f) {
        auto a = group->add_action(name, [f] { f(); });
        if (needs_item) m_on_item.push_back(a);
        return a;
    };
    const auto make = [this](bool folder) {
        const std::string in = target_folder();
        ask_name(folder ? "New folder" : "New file", "Create", in, "",
                 [this, in, folder](const std::string& name) { if (on_new) on_new(in, name, folder); });
    };
    add("new-file", false, [make] { make(false); });
    add("new-folder", false, [make] { make(true); });
    add("rename", true, [this] {
        const std::string path = m_target;
        const fs::path p(path);
        ask_name("Rename", "Rename", p.parent_path().string(), p.filename().string(),
                 [this, path](const std::string& name) { if (on_rename) on_rename(path, name); });
    });
    m_act_duplicate = add("duplicate", true, [this] { if (on_duplicate) on_duplicate(std::string(m_target)); });
    m_act_compare = add("compare", false, [this] { if (on_compare) on_compare(std::string(m_target)); });
    add("trash", true, [this] {
        const std::string path = m_target;
        const int at = m_tree.find(path);
        const bool here = m_list.has_focus() || (get_root() && get_root()->get_focus() && get_root()->get_focus()->is_ancestor(m_list));
        if (on_trash) on_trash(path);
        if (at < 0 || m_tree.find(path) >= 0) return;   // it is still there
        const int next = std::min(at, static_cast<int>(m_tree.rows().size()) - 1);
        if (next >= 0) go_to_row(next, here);
        else if (here) m_list.grab_focus();
    });
    add("info", false, [this] { if (on_info) on_info(m_target.empty() ? root() : m_target); });
    add("copy-path", false, [this] { if (on_copy_path) on_copy_path(m_target.empty() ? root() : m_target); });
    insert_action_group("tree", group);

    auto menu = Gio::Menu::create();
    auto fresh = Gio::Menu::create();
    fresh->append("New File…", "tree.new-file");
    fresh->append("New Folder…", "tree.new-folder");
    menu->append_section(fresh);
    auto item = Gio::Menu::create();
    item->append("Rename…", "tree.rename");
    item->append("Duplicate", "tree.duplicate");
    item->append("Move to Trash", "tree.trash");
    menu->append_section(item);
    auto git = Gio::Menu::create();
    git->append("Compare with Last Commit", "tree.compare");
    menu->append_section(git);
    auto rest = Gio::Menu::create();
    rest->append("Info", "tree.info");
    rest->append("Copy Path", "tree.copy-path");
    rest->append("Show Build Folders", "win.show-all");
    menu->append_section(rest);
    m_menu.set_menu_model(menu);
    m_menu.set_has_arrow(false);
    m_menu.set_halign(Gtk::Align::START);
    m_menu.set_parent(*this);
    m_name_box.set_parent(*this);
    m_name_box.set_position(Gtk::PositionType::BOTTOM);
}

void FolderPane::show_menu(const std::string& path, double x, double y) {
    if (root().empty()) return;
    m_target = path;
    const int at = m_tree.find(path);
    for (const auto& a : m_on_item) a->set_enabled(at >= 0);
    m_act_duplicate->set_enabled(at >= 0 && !m_tree.rows()[static_cast<std::size_t>(at)].folder);
    const auto mark = git_look && at >= 0 && !m_tree.rows()[static_cast<std::size_t>(at)].folder ? git_look(path).mark : core::GitMark::None;
    m_act_compare->set_enabled(mark == core::GitMark::Changed || mark == core::GitMark::Conflict);
    m_menu.set_pointing_to({static_cast<int>(x), static_cast<int>(y), 1, 1});
    m_menu.popup();
}

std::string FolderPane::target_folder() const {
    const int at = m_tree.find(m_target);
    if (at < 0) return root();
    return m_tree.rows()[static_cast<std::size_t>(at)].folder ? m_target : fs::path(m_target).parent_path().string();
}

void FolderPane::ask_name(const std::string& heading, const std::string& button, const std::string& folder,
                          const std::string& now, std::function<void(const std::string&)> then) {
    auto box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 8);
    box->set_margin(6);
    const bool at_root = folder == root();
    auto title = Gtk::make_managed<Gtk::Label>(
        now.empty() && !at_root ? heading + " in " + shown(fs::path(folder).filename().string()) : heading);
    title->set_xalign(0.0f);
    title->add_css_class("heading");
    auto entry = Gtk::make_managed<widgets::Entry>(widgets::unregistered, "shell.tree.name");
    entry->set_width_chars(28);
    entry->set_text(shown(now));
    auto trouble = Gtk::make_managed<Gtk::Label>();
    trouble->set_xalign(0.0f);
    trouble->set_wrap(true);
    trouble->set_max_width_chars(28);
    trouble->add_css_class("dim");
    trouble->set_visible(false);
    auto go = Gtk::make_managed<Gtk::Button>(button);
    go->add_css_class("act");
    go->set_halign(Gtk::Align::END);
    go->set_sensitive(false);
    for (Gtk::Widget* w : std::initializer_list<Gtk::Widget*>{title, entry, trouble, go}) box->append(*w);

    entry->signal_changed().connect([=] {
        const std::string name = entry->get_text();
        const std::string why = core::name_trouble(folder, name, now);
        trouble->set_text(why);
        trouble->set_visible(!why.empty() && !name.empty());
        go->set_sensitive(why.empty() && name != now);
    });
    // From the idle loop: `then` may rebuild the rows, and this box is still
    // in the middle of its own click.
    const auto done = [this, entry, go, then] {
        if (!go->get_sensitive()) return;
        const std::string name = entry->get_text();
        go->set_sensitive(false);
        m_name_box.popdown();
        Glib::signal_idle().connect_once([then, name] { then(name); });
    };
    entry->signal_activate().connect(done);
    go->signal_clicked().connect(done);

    m_name_box.set_child(*box);
    m_name_box.set_pointing_to(now.empty() && at_root ? place_of("") : place_of(now.empty() ? folder : m_target));
    // From the idle loop too: the menu this came from closes after its action,
    // and would take the box with it.
    Glib::signal_idle().connect_once([this, entry, now] {
        m_name_box.popup();
        entry->grab_focus();
        // "main" of "main.cpp": what is usually meant
        const auto stem = Glib::ustring(shown(fs::path(now).stem().string()));
        entry->select_region(0, now.empty() ? -1 : static_cast<int>(stem.size()));
    });
}

}  // namespace naomi
