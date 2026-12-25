#include "FolderPane.hpp"

#include "Log.hpp"
#include "Names.hpp"

#include <giomm/contenttype.h>
#include <giomm/file.h>
#include <glibmm/main.h>
#include <glibmm/markup.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/gestureclick.h>
#include <gtkmm/listitem.h>
#include <gtkmm/signallistitemfactory.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <utility>

namespace fs = std::filesystem;

namespace naomi {

using Row = core::FolderTree::Row;

class FolderPane::Item : public Glib::Object {
public:
    static Glib::RefPtr<Item> create(const Row& r) { return Glib::make_refptr_for_instance(new Item(r)); }
    Row row;
private:
    explicit Item(const Row& r) : row(r) {}
};

// Rows are recycled: a Line is wired once and always asks `item` who it is now.
struct FolderPane::Line {
    Gtk::Box   box{Gtk::Orientation::HORIZONTAL, 6};
    Gtk::Image arrow, icon;
    Gtk::Label name, tag, mark;
    Glib::RefPtr<Item> item;
};

FolderPane::FolderPane(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::VERTICAL),
      m_head("shell.tree.head", Gtk::Orientation::HORIZONTAL, 2),
      m_title("shell.tree.title"),
      m_branch("shell.tree.branch"),
      m_new_file("shell.tree.new_file"),
      m_new_folder("shell.tree.new_folder"),
      m_papers("shell.tree.papers", Gtk::Orientation::HORIZONTAL, 4),
      m_scroller("shell.tree.scroller") {
    add_css_class("tree");
    m_title.set_xalign(0.0f);
    m_title.set_hexpand(true);
    m_title.set_ellipsize(Pango::EllipsizeMode::END);
    m_title.add_css_class("section");
    m_head.add_css_class("tree-head");
    m_head.append(m_title);
    m_branch.add_css_class("tag");
    m_branch.set_ellipsize(Pango::EllipsizeMode::MIDDLE);
    m_branch.set_max_width_chars(16);
    m_head.append(m_branch);
    const auto button = [this](widgets::Button& b, const char* icon, const char* tip, const char* action) {
        b.set_icon_name(icon);
        b.set_tooltip_text(tip);
        b.set_has_frame(false);
        b.signal_clicked().connect([this, action] {
            m_target = selected();
            activate_action(action);
        });
        m_head.append(b);
    };
    button(m_new_file, "document-new-symbolic", "New file here", "tree.new-file");
    button(m_new_folder, "folder-new-symbolic", "New folder here", "tree.new-folder");
    append(m_head);

    m_papers.add_css_class("papers");
    m_papers.set_homogeneous(true);
    for (const auto& p : core::papers()) {
        auto b = std::make_unique<widgets::Button>("shell.tree.paper." + p.id);
        auto label = Gtk::make_managed<Gtk::Label>(p.title);
        label->set_ellipsize(Pango::EllipsizeMode::END);   // or they keep the tree wide
        b->set_child(*label);
        b->set_action_name("win.paper-" + p.id);
        b->set_hexpand(true);
        m_papers.append(*b);
        m_paper.push_back(std::move(b));
    }
    append(m_papers);
    build_list();
    build_menu();
}

FolderPane::~FolderPane() {
    m_soon.disconnect();
    m_menu.unparent();
    m_name_box.unparent();
    m_list.set_factory({});
}

// ── The list ───────────────────────────────────────────────────────────────

void FolderPane::build_list() {
    m_items = Gio::ListStore<Item>::create();
    m_selection = Gtk::SingleSelection::create(m_items);
    m_selection->set_autoselect(false);
    m_selection->set_can_unselect(true);
    m_selection->property_selected().signal_changed().connect([this] { if (on_selected) on_selected(selected()); });

    auto factory = Gtk::SignalListItemFactory::create();
    factory->signal_setup().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        auto* line = new Line;
        line->name.set_xalign(0.0f);
        line->name.set_ellipsize(Pango::EllipsizeMode::END);
        line->name.set_hexpand(true);
        line->arrow.set_pixel_size(12);
        line->box.append(line->arrow);
        line->box.append(line->icon);
        line->box.append(line->name);
        line->tag.add_css_class("tag");
        line->tag.set_ellipsize(Pango::EllipsizeMode::MIDDLE);
        line->tag.set_max_width_chars(16);
        line->box.append(line->tag);
        line->box.append(line->mark);

        auto click = Gtk::GestureClick::create();
        click->set_button(GDK_BUTTON_PRIMARY);
        click->signal_released().connect([this, line](int n, double, double) {
            if (n == 1 && line->item) press(std::string(line->item->row.path));   // a double click is one press
        });
        line->box.add_controller(click);
        auto right = Gtk::GestureClick::create();
        right->set_button(GDK_BUTTON_SECONDARY);
        right->signal_pressed().connect([this, line, g = right.get()](int, double x, double y) {
            if (!line->item) return;
            g->set_state(Gtk::EventSequenceState::CLAIMED);   // not the empty space's menu too
            double px = 0, py = 0;
            line->box.translate_coordinates(*this, x, y, px, py);
            const std::string path = line->item->row.path;
            go_to_row(m_tree.find(path), false);
            show_menu(path, px, py);
        });
        line->box.add_controller(right);

        li->set_child(line->box);
        m_lines[&line->box] = line;
    });
    factory->signal_bind().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        const auto it = m_lines.find(li->get_child());
        if (it == m_lines.end()) return;
        it->second->item = std::dynamic_pointer_cast<Item>(li->get_item());
        paint(*it->second);
    });
    factory->signal_unbind().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        const auto it = m_lines.find(li->get_child());
        if (it != m_lines.end()) it->second->item.reset();
    });
    factory->signal_teardown().connect([this](const Glib::RefPtr<Gtk::ListItem>& li) {
        const auto it = m_lines.find(li->get_child());
        if (it == m_lines.end()) return;
        auto* line = it->second;
        m_lines.erase(it);
        li->unset_child();
        delete line;
    });

    m_list.set_name("shell.tree.list");
    m_list.set_model(m_selection);
    m_list.set_factory(factory);

    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect([this](guint k, guint, Gdk::ModifierType s) { return key(k, s); }, false);
    m_list.add_controller(keys);

    auto right = Gtk::GestureClick::create();   // below the last row
    right->set_button(GDK_BUTTON_SECONDARY);
    right->signal_pressed().connect([this](int, double x, double y) {
        double px = 0, py = 0;
        m_scroller.translate_coordinates(*this, x, y, px, py);
        show_menu("", px, py);
    });
    m_scroller.add_controller(right);

    m_scroller.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_scroller.set_vexpand(true);
    m_scroller.set_child(m_list);
    append(m_scroller);
}

void FolderPane::paint(Line& line) {
    const Row& r = line.item->row;
    line.box.set_margin_start(r.depth * 14);
    line.arrow.set_from_icon_name(r.expanded ? "pan-down-symbolic" : "pan-end-symbolic");
    line.arrow.set_opacity(r.folder ? 1.0 : 0.0);
    // What a part is, where its name alone doesn't say
    const char *icon = nullptr, *tag = "", *tip = "";
    switch (r.part) {
        case core::Part::Code:    icon = "applications-engineering-symbolic"; tag = "code"; tip = "The project's code"; break;
        case core::Part::Docs:    icon = "folder-documents-symbolic"; tip = "The project's documents"; break;
        case core::Part::Scripts: icon = "application-x-executable-symbolic"; tip = "Scripts for the project as a whole"; break;
        case core::Part::Backups: icon = "drive-harddisk-symbolic"; tip = "The zips of earlier sessions"; break;
        case core::Part::None: break;
    }
    const GitLook git = git_look ? git_look(r.path) : GitLook{};
    line.tag.set_text(git.branch.empty() ? tag : git.branch);
    line.tag.set_visible(*tag || !git.branch.empty());
    const char *letter = "", *kind = "", *word = "";   // git's own letters
    switch (git.mark) {
        case core::GitMark::Changed:  letter = "M"; kind = "changed"; word = "Changed since the last commit"; break;
        case core::GitMark::New:      letter = "N"; kind = "new"; word = "New: not in the last commit"; break;
        case core::GitMark::Conflict: letter = "!"; kind = "conflict"; word = "In conflict: both sides changed it"; break;
        case core::GitMark::Inside:   letter = "●"; kind = "inside"; word = "Something in it changed since the last commit"; break;
        case core::GitMark::Gone: case core::GitMark::None: break;
    }
    line.mark.set_text(letter);
    line.mark.set_visible(*letter);
    line.mark.set_css_classes({"git-mark", kind});
    std::string say = tip;
    if (!git.branch.empty()) say += (say.empty() ? "" : "\n") + ("Branch " + git.branch) + "\n" + git.summary;
    else if (*word) say += (say.empty() ? "" : "\n") + std::string(word);
    line.box.set_tooltip_text(say);
    if (icon) line.icon.set_from_icon_name(icon);
    else if (r.folder) line.icon.set_from_icon_name(r.expanded ? "folder-open-symbolic" : "folder-symbolic");
    else {
        bool unsure = false;
        line.icon.set(Gio::content_type_get_symbolic_icon(Gio::content_type_guess(r.name, nullptr, 0, unsure)));
    }
    line.name.set_text(shown(r.name));
}

void FolderPane::paint_head() {
    const auto& project = m_tree.layout();
    const auto name = fs::path(root()).filename().string();
    if (project) m_title.set_markup(Glib::Markup::escape_text(shown(project.name)) + "  <span weight=\"normal\" letter_spacing=\"0\">project</span>");
    else m_title.set_text(shown(name.empty() ? root() : name));
    m_title.set_tooltip_text(shown(root()));
    m_new_file.set_visible(!root().empty());   // no folder: there is nowhere to make one
    m_new_folder.set_visible(!root().empty());
    const GitLook git = git_look ? git_look(root()) : GitLook{};
    m_branch.set_text(git.branch);
    m_branch.set_visible(!git.branch.empty());
    m_branch.set_tooltip_text("Branch " + git.branch + "\n" + git.summary);
    bool any = false;
    for (std::size_t i = 0; i < m_paper.size(); ++i) {
        const auto path = core::find_paper(root(), core::papers()[i]);
        m_paper[i]->set_visible(!path.empty());
        m_paper[i]->set_tooltip_text(shown(path));
        any = any || !path.empty();
    }
    m_papers.set_visible(any);
}

// Only the stretch that changed is replaced, so the scroll position, the
// selection and the keyboard stay where they are.
void FolderPane::sync() {
    const auto& want = m_tree.rows();
    const std::string was = selected();
    const auto have = m_items->get_n_items();
    const auto same = [&](guint i, std::size_t k) {
        const auto& r = m_items->get_item(i)->row;
        return r.path == want[k].path && r.folder == want[k].folder && r.depth == want[k].depth;
    };
    guint head = 0;
    while (head < have && head < want.size() && same(head, head)) ++head;
    guint tail = 0;
    while (tail < have - head && tail < want.size() - head && same(have - 1 - tail, want.size() - 1 - tail)) ++tail;
    std::vector<Glib::RefPtr<Item>> fresh;
    for (std::size_t k = head; k < want.size() - tail; ++k) fresh.push_back(Item::create(want[k]));
    if (have - head - tail > 0 || !fresh.empty()) m_items->splice(head, have - head - tail, fresh);

    for (guint i = 0; i < want.size(); ++i) m_items->get_item(i)->row = want[i];
    for (const auto& [_, line] : m_lines) if (line->item) paint(*line);

    if (selected() != was) {
        const int at = m_tree.find(was);
        m_selection->set_selected(at < 0 ? GTK_INVALID_LIST_POSITION : static_cast<guint>(at));
    }
    paint_head();
    watch();
    if (on_folders) on_folders();
}

void FolderPane::repaint() {
    for (const auto& [_, line] : m_lines) if (line->item) paint(*line);
    paint_head();
}

std::string FolderPane::selected() const {
    const auto i = m_selection->get_selected();
    return i < m_items->get_n_items() ? m_items->get_item(i)->row.path : "";
}

void FolderPane::go_to_row(int row, bool focus) {
    if (row < 0 || static_cast<guint>(row) >= m_items->get_n_items()) return;
    // gtkmm 4.10 has no wrapper for this one.
    gtk_list_view_scroll_to(m_list.gobj(), static_cast<guint>(row),
                            static_cast<GtkListScrollFlags>(GTK_LIST_SCROLL_SELECT | (focus ? GTK_LIST_SCROLL_FOCUS : 0)), nullptr);
}

void FolderPane::focus_list() {
    const int at = m_tree.find(selected());
    if (at >= 0) go_to_row(at, true);
    else if (!m_tree.rows().empty()) go_to_row(0, true);
    m_list.grab_focus();
}

// ── What it does ───────────────────────────────────────────────────────────

void FolderPane::open(const std::string& root, const std::vector<std::string>& expanded) {
    m_gone = false;
    m_tree.open(root);
    if (!expanded.empty()) m_tree.set_expanded(expanded);
    m_selection->set_selected(GTK_INVALID_LIST_POSITION);
    sync();
}

void FolderPane::show_all(bool on) {
    m_tree.show_all(on);
    sync();
}

void FolderPane::refresh() {
    m_soon.disconnect();
    const bool there = m_tree.refresh();
    if (!there && !m_gone && on_say) on_say("The folder " + root() + " is gone");
    m_gone = !there;
    sync();
}

void FolderPane::moved(const std::string& from, const std::string& to) {
    const std::string was = selected();
    m_tree.moved(from, to);
    refresh();
    if (core::is_inside(was, from)) select(core::moved_path(was, from, to));
}

void FolderPane::select(const std::string& path) {
    if (root().empty()) return;
    if (path.empty() || !m_tree.reveal(path)) {
        m_selection->set_selected(GTK_INVALID_LIST_POSITION);
        return;
    }
    sync();
    if (selected() != path) go_to_row(m_tree.find(path), false);
}

void FolderPane::toggle(const Row& row) {
    std::string why;
    if (row.expanded) m_tree.collapse(row.path);
    else if (!m_tree.expand(row.path, why) && on_say) on_say(row.name + ": " + why);
    sync();
}

void FolderPane::press(const std::string& path) {
    const int at = m_tree.find(path);
    if (at < 0) return;
    const Row row = m_tree.rows()[static_cast<std::size_t>(at)];   // a copy: toggling rebuilds the rows
    if (row.folder) toggle(row);
    else if (on_open) on_open(row.path);
}

bool FolderPane::key(guint k, Gdk::ModifierType state) {
    const auto held = state & (Gdk::ModifierType::CONTROL_MASK | Gdk::ModifierType::SHIFT_MASK | Gdk::ModifierType::ALT_MASK);
    const std::string path = selected();
    const int at = m_tree.find(path);
    if ((k == GDK_KEY_F10 && held == Gdk::ModifierType::SHIFT_MASK) || k == GDK_KEY_Menu) {
        const auto where = place_of(path);
        show_menu(path, where.get_x() + 40, where.get_y() + where.get_height());
        return true;
    }
    if (at < 0 || held != Gdk::ModifierType{}) return false;
    const Row row = m_tree.rows()[static_cast<std::size_t>(at)];
    switch (k) {
        case GDK_KEY_Return: case GDK_KEY_KP_Enter: case GDK_KEY_space:
            press(path);
            return true;
        case GDK_KEY_Right:
            if (row.folder && !row.expanded) toggle(row);
            else if (row.expanded) go_to_row(at + 1, true);
            return true;
        case GDK_KEY_Left:
            if (row.expanded) toggle(row);
            else go_to_row(m_tree.find(fs::path(path).parent_path().string()), true);
            return true;
        case GDK_KEY_F2:
            m_target = path;
            activate_action("tree.rename");
            return true;
        case GDK_KEY_Delete:
            m_target = path;
            activate_action("tree.trash");
            return true;
        default: return false;
    }
}

// Where a row is, or the top of the tree if it isn't on screen.
Gdk::Rectangle FolderPane::place_of(const std::string& path) {
    for (const auto& [_, line] : m_lines) {
        if (!line->item || line->item->row.path != path || !line->box.get_mapped()) continue;
        double x = 0, y = 0;
        line->box.translate_coordinates(*this, 0, 0, x, y);
        if (y >= 0 && y < get_height()) return {static_cast<int>(x), static_cast<int>(y), line->box.get_width(), line->box.get_height()};
    }
    return {0, 0, get_width(), m_head.get_height()};
}

// ── The disk ───────────────────────────────────────────────────────────────

void FolderPane::watch() {
    std::map<std::string, Glib::RefPtr<Gio::FileMonitor>> now;
    auto folders = m_tree.watched();
    std::error_code ec;   // the papers come and go, too, in folders that may be shut or not in the tree
    for (const auto& f : core::paper_folders(root())) if (fs::is_directory(f, ec)) folders.push_back(f);
    for (const auto& folder : folders) {
        if (now.contains(folder)) continue;
        if (const auto it = m_watches.find(folder); it != m_watches.end()) { now.insert(*it); continue; }
        try {
            auto m = Gio::File::create_for_path(folder)->monitor_directory(Gio::FileMonitorFlags::WATCH_MOVES);
            m->signal_changed().connect([this](const Glib::RefPtr<Gio::File>&, const Glib::RefPtr<Gio::File>&, Gio::FileMonitor::Event e) {
                if (on_written && e != Gio::FileMonitor::Event::CHANGED) on_written();
                // What is in a file is not the tree's business.
                if (e == Gio::FileMonitor::Event::CHANGED || e == Gio::FileMonitor::Event::CHANGES_DONE_HINT ||
                    e == Gio::FileMonitor::Event::ATTRIBUTE_CHANGED) return;
                if (m_soon.connected()) return;   // a git pull is a thousand of these
                m_soon = Glib::signal_timeout().connect([this] { refresh(); return false; }, 150);
            });
            now[folder] = m;
        } catch (const Glib::Error& e) {
            if (auto lg = log::get(log::Area::App)) lg->warn("cannot watch '{}': {}", folder, e.what());
        }
    }
    m_watches = std::move(now);
}

}  // namespace naomi
