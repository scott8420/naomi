#include "EditorPane.hpp"

#include "Log.hpp"
#include "core/TextFile.hpp"

#include <glibmm/main.h>
#include <gtkmm/adjustment.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/eventcontrollerscroll.h>
#include <gtkmm/gestureclick.h>
#include <gtksourceview/gtksource.h>

#include <algorithm>
#include <filesystem>
#include <vector>

namespace naomi {

struct EditorPane::Source {
    GtkSourceBuffer* buffer = nullptr;
    GtkSourceView*   view = nullptr;
    bool             plain = false;
    std::vector<gulong> signals;
    bool             seeking = false;   // a go_to is still settling (see settle)
    sigc::connection settle_soon;

    GtkTextBuffer* text() const { return GTK_TEXT_BUFFER(buffer); }
    GtkTextIter caret() const {
        GtkTextIter it;
        gtk_text_buffer_get_iter_at_mark(text(), &it, gtk_text_buffer_get_insert(text()));
        return it;
    }
};

namespace {

// GtkSourceView reads colour schemes from real files only (5.12 lists a
// resource:// folder and then fails to open what it found), so each is written
// to ~/.cache/naomi/styles first. It also caches by id: the same id again gives
// the old colours, hence the count.
GtkSourceStyleScheme* make_scheme(const core::Palette& p) {
    static int count = 0;
    static const std::string dir = std::string(g_get_user_cache_dir()) + "/naomi/styles";
    auto* mgr = gtk_source_style_scheme_manager_get_default();
    if (count == 0) gtk_source_style_scheme_manager_append_search_path(mgr, dir.c_str());

    const std::string id = "naomi-" + std::to_string(++count);
    const std::string xml = core::palette_scheme(p, id);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::vector<std::filesystem::path> old;   // the last one, and an earlier run's
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".xml" && it->path().filename().string().starts_with("naomi")) old.push_back(it->path());
    for (const auto& f : old) std::filesystem::remove(f, ec);

    if (g_file_set_contents((dir + "/" + id + ".xml").c_str(), xml.c_str(), static_cast<gssize>(xml.size()), nullptr)) {
        gtk_source_style_scheme_manager_force_rescan(mgr);
        if (auto* s = gtk_source_style_scheme_manager_get_scheme(mgr, id.c_str())) return s;
    }
    if (auto lg = log::get(log::Area::Shell)) lg->error("the code's colours could not be written to {}", dir);
    return nullptr;
}

GtkSourceStyleScheme* g_scheme = nullptr;   // what mix() made last; ours to keep

void call(gpointer slot) {
    const auto& f = *static_cast<std::function<void()>*>(slot);
    if (f) f();
}

}  // namespace

EditorPane::EditorPane(std::string_view name)
    : widgets::ScrolledWindow(name), m(std::make_unique<Source>()) {
    gtk_source_init();
    m->buffer = gtk_source_buffer_new(nullptr);
    m->view = GTK_SOURCE_VIEW(gtk_source_view_new_with_buffer(m->buffer));   // holds its own ref; ours goes in ~

    gtk_source_buffer_set_highlight_matching_brackets(m->buffer, TRUE);
    // What is typed is what is saved: no newline the user can't see.
    gtk_source_buffer_set_implicit_trailing_newline(m->buffer, FALSE);
    gtk_text_buffer_set_max_undo_levels(m->text(), 0);   // 0 = no limit

    gtk_source_view_set_show_line_numbers(m->view, TRUE);
    gtk_source_view_set_highlight_current_line(m->view, TRUE);
    gtk_source_view_set_auto_indent(m->view, TRUE);
    gtk_source_view_set_indent_on_tab(m->view, TRUE);
    gtk_source_view_set_smart_backspace(m->view, TRUE);
    gtk_source_view_set_smart_home_end(m->view, GTK_SOURCE_SMART_HOME_END_BEFORE);
    gtk_source_view_set_tab_width(m->view, 4);
    gtk_source_view_set_insert_spaces_instead_of_tabs(m->view, TRUE);

    auto* tv = GTK_TEXT_VIEW(m->view);
    gtk_text_view_set_monospace(tv, TRUE);
    gtk_text_view_set_left_margin(tv, 8);
    gtk_text_view_set_right_margin(tv, 12);
    gtk_text_view_set_top_margin(tv, 6);
    gtk_text_view_set_bottom_margin(tv, 80);   // the last line can leave the window's edge
    gtk_widget_set_name(GTK_WIDGET(m->view), "shell.editor.view");
    gtk_widget_add_css_class(GTK_WIDGET(m->view), "code");

    set_hexpand(true);
    set_vexpand(true);
    gtk_scrolled_window_set_child(gobj(), GTK_WIDGET(m->view));

    get_vadjustment()->signal_changed().connect([this] { settle(); });
    const auto stop = [this] { m->seeking = false; };
    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    keys->signal_key_pressed().connect([stop](guint, guint, Gdk::ModifierType) { stop(); return false; }, false);
    add_controller(keys);
    auto wheel = Gtk::EventControllerScroll::create();
    wheel->set_flags(Gtk::EventControllerScroll::Flags::BOTH_AXES);
    wheel->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    wheel->signal_scroll().connect([stop](double, double) { stop(); return false; }, false);
    add_controller(wheel);
    auto press = Gtk::GestureClick::create();
    press->set_button(0);   // any
    press->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    press->signal_pressed().connect([stop](int, double, double) { stop(); });
    add_controller(press);

    const auto watch = [this](const char* signal, std::function<void()>& slot) {
        m->signals.push_back(g_signal_connect_swapped(m->buffer, signal, G_CALLBACK(call), &slot));
    };
    wear();
    watch("modified-changed", on_modified);
    watch("notify::cursor-position", on_caret);
    watch("notify::can-undo", on_undo_state);
    watch("notify::can-redo", on_undo_state);
}

EditorPane::~EditorPane() {
    m->settle_soon.disconnect();
    for (const auto id : m->signals) g_signal_handler_disconnect(m->buffer, id);
    g_object_unref(m->buffer);
}

bool EditorPane::mix(const core::Palette& p) {
    gtk_source_init();
    auto* scheme = make_scheme(p);
    const bool ours = scheme != nullptr;
    if (!ours)   // never dark text on a dark ground: GTK's own, light or dark to match
        scheme = gtk_source_style_scheme_manager_get_scheme(gtk_source_style_scheme_manager_get_default(),
                                                            p.light() ? "Adwaita" : "Adwaita-dark");
    g_set_object(&g_scheme, scheme);
    return ours;
}

void EditorPane::wear() {
    if (g_scheme) gtk_source_buffer_set_style_scheme(m->buffer, g_scheme);
}

void EditorPane::load(const std::string& text, const std::string& path, bool plain) {
    m->plain = plain;
    m->seeking = false;
    gtk_source_buffer_set_language(m->buffer, nullptr);   // don't colour the old text on its way out
    gtk_text_buffer_begin_irreversible_action(m->text());
    gtk_text_buffer_set_text(m->text(), text.c_str(), static_cast<int>(text.size()));
    gtk_text_buffer_end_irreversible_action(m->text());

    GtkTextIter top;
    gtk_text_buffer_get_start_iter(m->text(), &top);
    gtk_text_buffer_place_cursor(m->text(), &top);
    gtk_text_buffer_set_modified(m->text(), FALSE);
    set_language_for(path);
}

std::string EditorPane::text() const {
    GtkTextIter a, b;
    gtk_text_buffer_get_bounds(m->text(), &a, &b);
    char* s = gtk_text_buffer_get_text(m->text(), &a, &b, TRUE);
    std::string out(s);
    g_free(s);
    return out;
}

void EditorPane::set_language_for(const std::string& path) {
    const std::string all = text();
    GtkSourceLanguage* lang = nullptr;
    if (!path.empty()) {
        const std::string name = std::filesystem::path(path).filename().string();
        // The name alone finds nothing for Makefile or x.service: the content
        // type (from the name and the first bytes) does.
        gboolean unsure = FALSE;
        char* type = g_content_type_guess(name.c_str(), reinterpret_cast<const guchar*>(all.data()),
                                          std::min<gsize>(all.size(), 4096), &unsure);
        lang = gtk_source_language_manager_guess_language(gtk_source_language_manager_get_default(),
                                                          name.c_str(), unsure ? nullptr : type);
        g_free(type);
    }
    gtk_source_buffer_set_language(m->buffer, lang);
    gtk_source_buffer_set_highlight_syntax(m->buffer, !m->plain);

    // A Makefile with spaces is broken, so its tabs are not a matter of taste.
    const std::string id = lang ? gtk_source_language_get_id(lang) : "";
    const bool tabs = id == "makefile" || core::indents_with_tabs(all);
    gtk_source_view_set_insert_spaces_instead_of_tabs(m->view, !tabs);
}

std::string EditorPane::language() const {
    auto* lang = gtk_source_buffer_get_language(m->buffer);
    return lang ? gtk_source_language_get_name(lang) : "Plain text";
}

bool EditorPane::modified() const { return gtk_text_buffer_get_modified(m->text()); }
void EditorPane::set_saved()      { gtk_text_buffer_set_modified(m->text(), FALSE); }

bool EditorPane::can_undo() const { return gtk_text_buffer_get_can_undo(m->text()); }
bool EditorPane::can_redo() const { return gtk_text_buffer_get_can_redo(m->text()); }

void EditorPane::undo() {
    if (!can_undo()) return;
    gtk_text_buffer_undo(m->text());
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(m->view), gtk_text_buffer_get_insert(m->text()));
}

void EditorPane::redo() {
    if (!can_redo()) return;
    gtk_text_buffer_redo(m->text());
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(m->view), gtk_text_buffer_get_insert(m->text()));
}

void EditorPane::go_to(int line, int column) {
    const int last = gtk_text_buffer_get_line_count(m->text());
    GtkTextIter it;
    gtk_text_buffer_get_iter_at_line(m->text(), &it, std::clamp(line, 1, last) - 1);
    for (int i = 1; i < column && !gtk_text_iter_ends_line(&it); ++i) gtk_text_iter_forward_char(&it);
    gtk_text_buffer_place_cursor(m->text(), &it);
    m->seeking = true;
    scroll_to_caret();
}

void EditorPane::scroll_to_caret() {
    // By mark, not iter: a view that has no size yet remembers this and scrolls
    // once it does.
    gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(m->view), gtk_text_buffer_get_insert(m->text()), 0.0, TRUE, 0.0, 0.35);
}

// GTK measures a long file in the background, and until it has, "line 9000" is
// at the wrong height: one scroll lands near the top. So each time the height
// changes, scroll again -- until the user does anything at all.
void EditorPane::settle() {
    if (!m->seeking || m->settle_soon.connected()) return;
    m->settle_soon = Glib::signal_idle().connect([this] {
        if (m->seeking) scroll_to_caret();
        return false;
    });
}

int EditorPane::line() const {
    const GtkTextIter it = m->caret();
    return gtk_text_iter_get_line(&it) + 1;
}

int EditorPane::column() const {
    const GtkTextIter it = m->caret();
    return gtk_text_iter_get_line_offset(&it) + 1;
}

void EditorPane::focus_text() { gtk_widget_grab_focus(GTK_WIDGET(m->view)); }

}  // namespace naomi
