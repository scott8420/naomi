#include "QuickOpenBox.hpp"

#include "Names.hpp"
#include "core/OpenTarget.hpp"
#include "core/Workspace.hpp"


#include <gtkmm/adjustment.h>
#include <gtkmm/eventcontrollerfocus.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/listboxrow.h>

#include <algorithm>
#include <filesystem>
#include <utility>

namespace fs = std::filesystem;

namespace naomi {

QuickOpenBox::QuickOpenBox(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::VERTICAL, 6),
      m_entry("shell.quick.entry"),
      m_scroller("shell.quick.scroller"),
      m_note("shell.quick.note") {
    add_css_class("quick-open");
    set_halign(Gtk::Align::CENTER);
    set_valign(Gtk::Align::START);
    set_margin_top(12);
    set_size_request(560, -1);
    set_visible(false);

    m_entry.set_placeholder_text("Part of a file's name");
    m_list.set_name("shell.quick.list");
    m_list.set_selection_mode(Gtk::SelectionMode::BROWSE);
    m_list.set_activate_on_single_click(true);
    m_list.set_focusable(false);
    m_scroller.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_scroller.set_propagate_natural_height(true);
    m_scroller.set_max_content_height(380);
    m_scroller.set_focusable(false);
    m_scroller.set_child(m_list);
    m_note.set_xalign(0.0f);
    m_note.add_css_class("dim");
    append(m_entry);
    append(m_scroller);
    append(m_note);

    m_entry.signal_changed().connect([this] { if (get_visible()) find(); });
    m_entry.signal_activate().connect([this] {
        auto* row = m_list.get_selected_row();
        choose(row ? row->get_index() : -1);
    });
    m_list.signal_row_activated().connect([this](Gtk::ListBoxRow* row) { choose(row->get_index()); });

    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect([this](guint k, guint, Gdk::ModifierType) {
        switch (k) {
            case GDK_KEY_Down: case GDK_KEY_KP_Down: move(1); return true;
            case GDK_KEY_Up: case GDK_KEY_KP_Up:     move(-1); return true;
            case GDK_KEY_Page_Down: move(8); return true;
            case GDK_KEY_Page_Up:   move(-8); return true;
            case GDK_KEY_Escape:    stop(); if (on_closed) on_closed(); return true;
            default: return false;
        }
    }, false);
    add_controller(keys);

    auto focus = Gtk::EventControllerFocus::create();
    focus->signal_leave().connect([this] { stop(); });
    add_controller(focus);

    m_done.connect([this] { arrived(); });
}

QuickOpenBox::~QuickOpenBox() = default;

void QuickOpenBox::start(const std::string& root, bool show_all, const std::vector<std::string>& recent) {
    m_recent = recent;
    if (m_files_of != root || m_all != show_all) m_files.set_files({});
    m_root = root;
    m_all = show_all;
    if (root.empty()) {
        m_files.set_files(recent);
        m_files_of = root;
    } else {
        m_reading = true;
        const int run = ++m_run;
        m_thread = std::jthread([this, root, show_all, run](std::stop_token enough) {   // the last one stops first
            bool cut = false;
            auto files = core::all_files(root, show_all, cut, [&] { return enough.stop_requested(); });
            if (enough.stop_requested()) return;
            std::sort(files.begin(), files.end(), core::name_before);
            {
                const std::lock_guard hold(m_lock);
                m_found = std::move(files);
                m_found_cut = cut;
                m_found_run = run;
            }
            m_done.emit();
        });
    }
    m_entry.set_text("");
    set_visible(true);
    m_entry.grab_focus();
    find();
}

void QuickOpenBox::arrived() {
    {
        const std::lock_guard hold(m_lock);
        if (m_found_run != m_run) return;
        m_files.set_files(std::exchange(m_found, {}));
        m_cut = m_found_cut;
    }
    m_files_of = m_root;
    m_reading = false;
    if (get_visible()) find();
}

void QuickOpenBox::stop() {
    if (!get_visible()) return;
    set_visible(false);
    m_thread.request_stop();
}

std::string QuickOpenBox::full(const std::string& shown) const {
    return shown.starts_with('/') ? shown : (fs::path(m_root) / shown).string();
}

void QuickOpenBox::find() {
    const auto typed = core::parse_target(m_entry.get_text(), [](const std::string&) { return false; }).path;
    const bool blank = typed.find_first_not_of(' ') == std::string::npos;
    m_shown.clear();
    if (blank) {
        for (const auto& p : m_recent)   // short, where the folder says the rest
            m_shown.push_back(!m_root.empty() && core::is_inside(p, m_root) ? fs::path(p).lexically_relative(m_root).string() : p);
    } else m_shown = m_files.find(typed);

    while (auto* row = m_list.get_first_child()) m_list.remove(*row);
    for (const auto& p : m_shown) {
        const fs::path file(p);
        auto box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 10);
        auto name = Gtk::make_managed<Gtk::Label>(shown(file.filename().string()));
        name->set_ellipsize(Pango::EllipsizeMode::END);
        auto where = Gtk::make_managed<Gtk::Label>(shown(file.parent_path().string()));
        where->set_ellipsize(Pango::EllipsizeMode::START);
        where->set_hexpand(true);
        where->set_xalign(1.0f);
        where->add_css_class("dim");
        box->append(*name);
        box->append(*where);
        auto row = Gtk::make_managed<Gtk::ListBoxRow>();
        row->set_child(*box);
        row->set_focusable(false);
        m_list.append(*row);
    }
    if (auto* first = m_list.get_row_at_index(0)) m_list.select_row(*first);
    m_scroller.set_visible(!m_shown.empty());
    m_scroller.get_vadjustment()->set_value(0);

    std::string note;
    if (m_reading && !blank) note = "Still reading the folder…";
    else if (m_shown.empty()) note = blank ? "" : "No file matches";
    else if (m_cut && !blank && !m_root.empty())
        note = "This folder is very big: only its first " + std::to_string(m_files.size()) + " files are searched";
    m_note.set_text(note);
    m_note.set_visible(!note.empty());
}

void QuickOpenBox::move(int by) {
    if (m_shown.empty()) return;
    auto* now = m_list.get_selected_row();
    const int to = std::clamp((now ? now->get_index() : -1) + by, 0, static_cast<int>(m_shown.size()) - 1);
    auto* row = m_list.get_row_at_index(to);
    if (!row) return;
    m_list.select_row(*row);
    double x = 0, y = 0;   // the keyboard stays in the box, so nothing scrolls by itself
    row->translate_coordinates(m_list, 0, 0, x, y);
    m_scroller.get_vadjustment()->clamp_page(y, y + row->get_height());
}

void QuickOpenBox::choose(int row) {
    if (row < 0 || static_cast<std::size_t>(row) >= m_shown.size()) return;
    const std::string path = full(m_shown[static_cast<std::size_t>(row)]);
    const auto t = core::parse_target(m_entry.get_text(), [](const std::string&) { return false; });
    stop();
    if (on_open) on_open(path, t.line, t.column);
}

}  // namespace naomi
