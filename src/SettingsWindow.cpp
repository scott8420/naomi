#include "SettingsWindow.hpp"
#include "core/Servers.hpp"
#include "Registry.hpp"

#include <gtkmm/eventcontrollerfocus.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/filter.h>
#include <gtkmm/fontdialog.h>
#include <gtkmm/headerbar.h>

#include <algorithm>
#include <iterator>
#include <utility>

namespace naomi {

namespace {
constexpr const char* kStandard = "Monospace 11";   // what naomi.css says
constexpr std::pair<const char*, const char*> kIndents[] = {{"4", "4 spaces"}, {"2", "2 spaces"}, {"3", "3 spaces"}, {"8", "8 spaces"}, {"tab", "Tabs"}};   // the standard first
}

SettingsWindow::SettingsWindow(Gtk::Window& parent)
    : m_names(Gtk::StringList::create({})),
      m_palette("shell.settings.palette"),
      m_font_back("shell.settings.font_back", "Standard"),
      m_wrap("shell.settings.wrap"),
      m_show_all("shell.settings.show_all"),
      m_check_typing("shell.settings.check_typing"),
      m_offer_typing("shell.settings.offer_typing"),
      m_indent("shell.settings.indent"),
      m_build("shell.settings.build") {
    set_name("shell.settings");
    add_css_class("look");
    registry::add("shell.settings", this);
    set_title("Settings");
    set_transient_for(parent);
    set_hide_on_close(true);
    set_default_size(560, 640);
    auto* header = Gtk::make_managed<Gtk::HeaderBar>();
    set_titlebar(*header);

    m_page.add_css_class("settings");
    m_whose.add_css_class("whose");
    m_whose.set_wrap(true);
    m_whose.set_xalign(0.0f);
    m_page.append(m_whose);

    m_page.append(m_project);
    auto& project = card("PROJECT", m_project);
    m_build.set_placeholder_text("./build.sh");
    m_build.set_width_chars(24);
    row(project, "Build command", "What Ctrl+Shift+B runs in the project's code folder. Empty: its build.sh", m_build);
    const auto build = [this] { if (!m_painting && build_chosen) build_chosen(m_build.get_text()); };
    m_build.signal_activate().connect(build);
    auto left = Gtk::EventControllerFocus::create();
    left->signal_leave().connect(build);
    m_build.add_controller(left);

    auto& look = card("LOOK", m_page);
    m_palette.set_model(m_names);
    m_palette.set_size_request(200, -1);
    row(look, "Palette", "Colours the window, the code and the preview", m_palette);
    m_palette.property_selected().signal_changed().connect([this] {
        const auto n = m_palette.get_selected();
        if (!m_painting && n < m_shelf.size() && palette_chosen) palette_chosen(m_shelf[n].id);
    });

    auto dialog = Gtk::FontDialog::create();
    dialog->set_title("The code's font");
    // Only those whose letters are all one width: columns must line up.
    // (gtkmm has no wrapper for GtkCustomFilter.)
    dialog->set_filter(Glib::wrap(GTK_FILTER(gtk_custom_filter_new([](gpointer item, gpointer) -> gboolean {
        PangoFontFamily* family = PANGO_IS_FONT_FACE(item) ? pango_font_face_get_family(PANGO_FONT_FACE(item))
                                : PANGO_IS_FONT_FAMILY(item) ? PANGO_FONT_FAMILY(item) : nullptr;
        return !family || pango_font_family_is_monospace(family);
    }, nullptr, nullptr))));
    m_font = std::make_unique<Gtk::FontDialogButton>(dialog);
    m_font->set_name("shell.settings.font");
    m_font->set_level(Gtk::FontLevel::FONT);
    m_font->set_use_font(true);
    m_font->property_font_desc().signal_changed().connect([this] {
        if (!m_painting && font_chosen) font_chosen(std::string(m_font->get_font_desc().to_string()));
    });
    m_font_back.set_tooltip_text("Back to the font Naomi comes with");
    m_font_back.signal_clicked().connect([this] { if (font_chosen) font_chosen(std::nullopt); });
    auto* fonts = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    fonts->append(m_font_back);
    fonts->append(*m_font);
    row(look, "Font", "For the code", *fonts);
    row(look, "Wrap long lines", "At the window's edge. The file stays as it is", m_wrap);
    m_wrap.property_active().signal_changed().connect([this] {
        if (!m_painting && wrap_chosen) wrap_chosen(m_wrap.get_active());
    });

    auto& folder = card("FOLDER", m_page);
    row(folder, "Show build folders", "build, .git and the like, in the tree and when searching", m_show_all);
    m_show_all.property_active().signal_changed().connect([this] {
        if (!m_painting && show_all_chosen) show_all_chosen(m_show_all.get_active());
    });

    auto& typing = card("WHILE TYPING", m_page);
    row(typing, "Mark errors", "In " + core::known_languages() + ", with programs that also find definitions and uses", m_check_typing);
    m_check_typing.property_active().signal_changed().connect([this] {
        if (!m_painting && check_typing_chosen) check_typing_chosen(m_check_typing.get_active());
    });
    row(typing, "Suggest names", "A list under the caret that you can type past. Ctrl+Space asks for it, also when this is off", m_offer_typing);
    m_offer_typing.property_active().signal_changed().connect([this] {
        if (!m_painting && offer_typing_chosen) offer_typing_chosen(m_offer_typing.get_active());
    });

    std::vector<Glib::ustring> ways;
    for (const auto& [_, title] : kIndents) ways.push_back(title);
    m_indent.set_model(Gtk::StringList::create(ways));
    row(typing, "Indent with", "In a file that doesn't show it yet. An .editorconfig comes first", m_indent);
    m_indent.property_selected().signal_changed().connect([this] {
        const auto n = m_indent.get_selected();
        if (!m_painting && n < std::size(kIndents) && indent_chosen)
            indent_chosen(n == 0 ? std::nullopt : std::optional<std::string>(kIndents[n].first));
    });

    auto& format = card("FORMAT ON SAVE", m_page);
    for (const auto& f : core::formatters()) {
        auto one = std::make_unique<widgets::Switch>("shell.settings.on_save." + f.id);
        auto* s = one.get();
        row(format, f.title, f.id == "cpp" ? "clang-format, in projects with a .clang-format" : f.tool.empty() ? "Spaces at line ends, the last newline" : f.tool, *s);
        s->property_active().signal_changed().connect([this, s, &f] {
            if (!m_painting && on_save_chosen) on_save_chosen(f, s->get_active());
        });
        m_on_save.push_back(std::move(one));
    }

    m_where.add_css_class("dim");
    m_where.add_css_class("caption");
    m_where.set_wrap(true);
    m_where.set_wrap_mode(Pango::WrapMode::WORD_CHAR);
    m_where.set_xalign(0.0f);
    m_where.set_margin_top(12);
    m_page.append(m_where);

    auto* scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
    scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    scroll->set_child(m_page);
    set_child(*scroll);

    auto keys = Gtk::EventControllerKey::create();
    keys->signal_key_pressed().connect([this](guint key, guint, Gdk::ModifierType state) {
        const auto ctrl = Gdk::ModifierType::CONTROL_MASK, shift = Gdk::ModifierType::SHIFT_MASK;
        const auto held = state & (ctrl | shift | Gdk::ModifierType::ALT_MASK);
        key = gdk_keyval_to_lower(key);
        if (key == GDK_KEY_Escape) { close(); return true; }
        const bool undo = key == GDK_KEY_z && held == ctrl;
        const bool redo = (key == GDK_KEY_z && held == (ctrl | shift)) || (key == GDK_KEY_y && held == ctrl);
        if ((undo || redo) && undo_asked) undo_asked(redo);
        return undo || redo;
    }, false);
    add_controller(keys);
}

SettingsWindow::~SettingsWindow() { registry::remove(this); }

Gtk::Box& SettingsWindow::card(const std::string& title, Gtk::Box& page) {
    auto* heading = Gtk::make_managed<Gtk::Label>(title);
    heading->add_css_class("section");
    heading->set_xalign(0.0f);
    heading->set_margin_top(14);
    page.append(*heading);
    auto* box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL);
    box->add_css_class("card");
    page.append(*box);
    return *box;
}

void SettingsWindow::row(Gtk::Box& card, const std::string& title, const std::string& below, Gtk::Widget& control) {
    auto* r = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 16);
    r->add_css_class("setting");
    auto* words = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL);
    words->set_valign(Gtk::Align::CENTER);
    words->set_margin_top(7);
    words->set_margin_bottom(7);
    words->set_hexpand(true);
    auto* name = Gtk::make_managed<Gtk::Label>(title);
    name->set_xalign(0.0f);
    words->append(*name);
    auto* more = Gtk::make_managed<Gtk::Label>(below);
    more->set_xalign(0.0f);
    more->set_wrap(true);
    more->add_css_class("dim");
    more->add_css_class("caption");
    words->append(*more);
    control.set_valign(Gtk::Align::CENTER);
    name->set_mnemonic_widget(control);   // what a screen reader calls it
    r->append(*words);
    r->append(control);
    card.append(*r);
}

void SettingsWindow::paint(const State& s) {
    m_painting = true;
    if (m_shelf != s.palettes) {
        m_shelf = s.palettes;
        std::vector<Glib::ustring> names;
        for (const auto& p : m_shelf) names.push_back(p.title);
        m_names->splice(0, m_names->get_n_items(), names);
    }
    const auto it = std::find_if(m_shelf.begin(), m_shelf.end(), [&](const auto& p) { return p.id == s.palette; });
    m_palette.set_selected(it == m_shelf.end() ? GTK_INVALID_LIST_POSITION : static_cast<guint>(it - m_shelf.begin()));
    m_font->set_font_desc(Pango::FontDescription(s.font.value_or(kStandard)));
    m_font_back.set_visible(s.font.has_value());
    m_wrap.set_active(s.wrap);
    m_show_all.set_active(s.show_all);
    m_check_typing.set_active(s.check_typing);
    m_offer_typing.set_active(s.offer_typing);
    m_offer_typing.set_sensitive(s.check_typing);   // one program does both
    std::size_t way = 0;
    for (std::size_t i = 0; i < std::size(kIndents); ++i) if (s.indent == kIndents[i].first) way = i;
    m_indent.set_selected(static_cast<guint>(way));
    set_title(s.project.empty() ? "Settings" : "Settings of “" + s.project + "”");
    m_whose.set_text("The project “" + s.project + "” is open, so what you change here is for it alone. It keeps only what differs from your own settings.");
    m_whose.set_visible(!s.project.empty());
    m_project.set_visible(!s.project.empty());
    if (std::string(m_build.get_text()) != s.build) m_build.set_text(s.build);
    m_where.set_text("Ctrl+Z here takes a change back. Kept in " + s.file);
    for (std::size_t i = 0; i < m_on_save.size() && i < s.on_save.size(); ++i) m_on_save[i]->set_active(s.on_save[i]);
    m_painting = false;
}

}  // namespace naomi
