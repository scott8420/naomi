#include "EditorPane.hpp"

#include "Log.hpp"
#include "core/Diff.hpp"
#include "core/TextFile.hpp"

#include <glibmm/main.h>
#include <gtkmm/adjustment.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/eventcontrollerscroll.h>
#include <gtkmm/gestureclick.h>
#include <gtksourceview/gtksource.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <vector>

namespace naomi {

struct EditorPane::Source {
    GtkSourceBuffer* buffer = nullptr;
    GtkSourceView*   view = nullptr;
    bool             plain = false;
    std::vector<gulong> signals;
    GtkSourceSearchContext* search = nullptr;   // made when first asked for
    bool             seeking = false;   // a scroll is still settling (see settle)
    GtkTextMark*     goal = nullptr;    // what it is to: the caret, or `top`
    GtkTextMark*     top = nullptr;
    double           down = 0.35;
    double           driven = -1;       // where scroll_to() left the view: not news
    sigc::connection settle_soon, undone;
    std::function<void()> after_undo;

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

    get_vadjustment()->signal_changed().connect([this] {
        settle();
        if (m->driven < 0 && on_scroll) on_scroll();   // it has a size now, or another
    });
    get_vadjustment()->signal_value_changed().connect([this] {
        if (std::abs(get_vadjustment()->get_value() - m->driven) < 1) return;
        m->driven = -1;
        if (on_scroll) on_scroll();
    });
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
    watch("changed", on_text);
    watch("notify::can-undo", on_undo_state);
    // Ctrl+Z is the view's own, and after a big step back it can end up far from
    // the caret. In a moment, once it has done its own scrolling.
    m->after_undo = [this] {
        m->undone.disconnect();
        m->undone = Glib::signal_idle().connect([this] { show_caret(); return false; });
    };
    for (const char* signal : {"undo", "redo"})
        m->signals.push_back(g_signal_connect_data(m->buffer, signal, G_CALLBACK(call), &m->after_undo, nullptr,
                                                   static_cast<GConnectFlags>(G_CONNECT_SWAPPED | G_CONNECT_AFTER)));
    watch("notify::can-redo", on_undo_state);
}

EditorPane::~EditorPane() {
    m->settle_soon.disconnect();
    m->undone.disconnect();
    for (const auto id : m->signals) g_signal_handler_disconnect(m->buffer, id);
    if (m->search) {
        g_signal_handlers_disconnect_by_data(m->search, &on_found);
        g_object_unref(m->search);
    }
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

namespace {
GtkSourceLanguage* language_of(const std::string& path, const std::string& all) {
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
    return lang;
}
}  // namespace

void EditorPane::set_language_for(const std::string& path) {
    const std::string all = text();
    auto* lang = language_of(path, all);
    gtk_source_buffer_set_highlight_syntax(m->buffer, !m->plain);   // first, or it starts on the long lines
    gtk_source_buffer_set_language(m->buffer, lang);

    // A Makefile with spaces is broken, so its tabs are not a matter of taste.
    const std::string id = lang ? gtk_source_language_get_id(lang) : "";
    const bool tabs = id == "makefile" || core::indents_with_tabs(all);
    gtk_source_view_set_insert_spaces_instead_of_tabs(m->view, !tabs);
}

std::string EditorPane::language() const {
    auto* lang = gtk_source_buffer_get_language(m->buffer);
    return lang ? gtk_source_language_get_name(lang) : "Plain text";
}

std::string EditorPane::language_id() const {
    auto* lang = gtk_source_buffer_get_language(m->buffer);
    return lang ? gtk_source_language_get_id(lang) : "";
}

std::string EditorPane::language_id(const std::string& path) const {
    auto* lang = language_of(path, text());
    return lang ? gtk_source_language_get_id(lang) : "";
}

bool EditorPane::modified() const { return gtk_text_buffer_get_modified(m->text()); }
void EditorPane::set_saved()      { gtk_text_buffer_set_modified(m->text(), FALSE); }

bool EditorPane::plain() const { return m->plain; }

bool EditorPane::can_undo() const { return gtk_text_buffer_get_can_undo(m->text()); }
bool EditorPane::can_redo() const { return gtk_text_buffer_get_can_redo(m->text()); }

void EditorPane::undo() {
    if (!can_undo()) return;
    gtk_text_buffer_undo(m->text());
}

void EditorPane::redo() {
    if (!can_redo()) return;
    gtk_text_buffer_redo(m->text());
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

void EditorPane::scroll_to_caret(double down) {
    m->goal = gtk_text_buffer_get_insert(m->text());
    m->down = down;
    scroll_to_goal();
}

void EditorPane::scroll_to_goal() {
    // By mark, not iter: a view that has no size yet remembers this and scrolls
    // once it does. 1.0: sideways only as far as it must.
    gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(m->view), m->goal, 0.0, TRUE, 1.0, m->down);
}

// GTK measures a long file in the background, and until it has, "line 9000" is
// at the wrong height: one scroll lands near the top. So each time the height
// changes, scroll again -- until the user does anything at all.
void EditorPane::settle() {
    if (!m->seeking || m->settle_soon.connected()) return;
    m->settle_soon = Glib::signal_idle().connect([this] {
        if (m->seeking) scroll_to_goal();
        return false;
    });
}

core::ScrollPlace EditorPane::place() const {
    auto* tv = GTK_TEXT_VIEW(m->view);
    GdkRectangle seen;
    gtk_text_view_get_visible_rect(tv, &seen);
    GtkTextIter at;
    int top = 0, height = 0;
    gtk_text_view_get_line_at_y(tv, &at, seen.y, nullptr);
    gtk_text_view_get_line_yrange(tv, &at, &top, &height);
    core::ScrollPlace p;
    p.line = 1 + gtk_text_iter_get_line(&at) + std::clamp(static_cast<double>(seen.y - top) / std::max(1, height), 0.0, 1.0);
    const auto v = get_vadjustment();
    const double page = v->get_page_size(), most = std::max(0.0, v->get_upper() - page), start = std::max(0.0, most - page);
    if (most > start) p.tail = std::clamp((v->get_value() - start) / (most - start), 0.0, 1.0);
    if (most > 0) p.part = std::clamp(v->get_value() / most, 0.0, 1.0);
    return p;
}

void EditorPane::scroll_to(const core::ScrollPlace& p) {
    const auto v = get_vadjustment();
    const double most = std::max(0.0, v->get_upper() - v->get_page_size());
    double to = p.part * most;
    if (p.line > 0) {
        auto* tv = GTK_TEXT_VIEW(m->view);
        const double line = std::clamp(p.line, 1.0, 1.0 + gtk_text_buffer_get_line_count(m->text()));
        GtkTextIter it;
        GdkRectangle seen;
        int top = 0, height = 0;
        gtk_text_buffer_get_iter_at_line(m->text(), &it, static_cast<int>(line) - 1);
        gtk_text_view_get_line_yrange(tv, &it, &top, &height);
        gtk_text_view_get_visible_rect(tv, &seen);
        to = std::min(most, v->get_value() + top + (line - std::floor(line)) * height - seen.y);
        to += (most - to) * std::clamp(p.tail, 0.0, 1.0);
    }
    m->seeking = false;
    m->driven = std::clamp(to, 0.0, most);
    v->set_value(m->driven);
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

// ── Finding ────────────────────────────────────────────────────────────────

void EditorPane::mark(const std::string& pattern, bool cases, bool shown) {
    if (!m->search) {
        if (pattern.empty()) return;
        auto* settings = gtk_source_search_settings_new();
        // Always an expression: core::Finder has written plain words as one.
        gtk_source_search_settings_set_regex_enabled(settings, TRUE);
        gtk_source_search_settings_set_wrap_around(settings, TRUE);
        m->search = gtk_source_search_context_new(m->buffer, settings);
        g_object_unref(settings);
        g_signal_connect_swapped(m->search, "notify::occurrences-count", G_CALLBACK(call), &on_found);
    }
    auto* settings = gtk_source_search_context_get_settings(m->search);
    gtk_source_search_context_set_highlight(m->search, shown);
    gtk_source_search_settings_set_case_sensitive(settings, cases);
    gtk_source_search_settings_set_search_text(settings, pattern.empty() ? nullptr : pattern.c_str());
}

void EditorPane::seek() {
    if (!m->search) return;
    GtkTextIter from, to, a, b;
    gboolean round = FALSE;
    gtk_text_buffer_get_selection_bounds(m->text(), &from, &to);
    if (gtk_source_search_context_forward(m->search, &from, &a, &b, &round)) {
        gtk_text_buffer_select_range(m->text(), &b, &a);
        show_caret();
    } else gtk_text_buffer_place_cursor(m->text(), &from);
}

EditorPane::Step EditorPane::step(int by) {
    if (!m->search) return Step::None;
    GtkTextIter from, to, a, b;
    gboolean round = FALSE;
    gtk_text_buffer_get_selection_bounds(m->text(), &from, &to);
    const bool ok = by > 0 ? gtk_source_search_context_forward(m->search, &to, &a, &b, &round)
                           : gtk_source_search_context_backward(m->search, &from, &a, &b, &round);
    if (!ok) return Step::None;
    gtk_text_buffer_select_range(m->text(), &b, &a);
    show_caret();
    return round ? Step::Round : Step::Went;
}

std::pair<int, int> EditorPane::found() const {
    if (!m->search) return {0, 0};
    GtkTextIter a, b;
    gtk_text_buffer_get_selection_bounds(m->text(), &a, &b);
    const int at = gtk_source_search_context_get_occurrence_position(m->search, &a, &b);
    return {std::max(at, 0), gtk_source_search_context_get_occurrences_count(m->search)};
}

std::string EditorPane::selected_line() const {
    GtkTextIter a, b;
    if (!gtk_text_buffer_get_selection_bounds(m->text(), &a, &b) || gtk_text_iter_get_line(&a) != gtk_text_iter_get_line(&b)) return {};
    char* s = gtk_text_buffer_get_text(m->text(), &a, &b, TRUE);
    std::string out(s);
    g_free(s);
    return out;
}

std::pair<std::size_t, std::size_t> EditorPane::selection() const {
    GtkTextIter top, a, b;
    gtk_text_buffer_get_start_iter(m->text(), &top);
    gtk_text_buffer_get_selection_bounds(m->text(), &a, &b);
    const auto bytes = [&](const GtkTextIter& to) {
        char* s = gtk_text_buffer_get_text(m->text(), &top, &to, TRUE);
        const std::string_view v(s);
        const std::size_t n = v.size();
        g_free(s);
        return n;
    };
    return {bytes(a), bytes(b)};
}

void EditorPane::select(int line, int column, int length) {
    go_to(line, column);
    GtkTextIter a = m->caret(), b = a;
    gtk_text_iter_forward_chars(&b, length);
    gtk_text_buffer_select_range(m->text(), &a, &b);
}

void EditorPane::apply(const std::vector<core::Edit>& edits) {
    if (edits.empty()) return;
    // Bytes to characters, in one walk; then from the end back, so the places
    // still to come stay right.
    const std::string all = text();
    std::vector<std::pair<int, int>> where;
    std::size_t at = 0;
    int chars = 0;
    const auto count = [&](std::size_t to) {
        for (; at < to && at < all.size(); ++at) chars += (static_cast<unsigned char>(all[at]) & 0xC0) != 0x80;
        return chars;
    };
    for (const auto& e : edits) {
        const int a = count(e.at);
        where.emplace_back(a, count(e.at + e.was.size()));
    }
    gtk_text_buffer_begin_user_action(m->text());
    for (std::size_t i = edits.size(); i-- > 0;) {
        GtkTextIter a, b;
        gtk_text_buffer_get_iter_at_offset(m->text(), &a, where[i].first);
        gtk_text_buffer_get_iter_at_offset(m->text(), &b, where[i].second);
        gtk_text_buffer_delete(m->text(), &a, &b);
        gtk_text_buffer_insert(m->text(), &a, edits[i].now.c_str(), static_cast<int>(edits[i].now.size()));
    }
    gtk_text_buffer_end_user_action(m->text());
}

void EditorPane::reshape(const std::vector<core::Edit>& edits) {
    if (edits.empty()) return;
    auto* tv = GTK_TEXT_VIEW(m->view);
    const std::string was = text();
    const auto bytes = [&](const GtkTextIter& to) {
        GtkTextIter top;
        gtk_text_buffer_get_start_iter(m->text(), &top);
        char* s = gtk_text_buffer_get_text(m->text(), &top, &to, TRUE);
        const std::string_view v(s);
        const std::size_t n = v.size();
        g_free(s);
        return n;
    };
    // What to hold still: the caret, or, if it is out of sight, the top line.
    GtkTextIter caret = m->caret(), other, line;
    gtk_text_buffer_get_iter_at_mark(m->text(), &other, gtk_text_buffer_get_selection_bound(m->text()));
    GdkRectangle seen, at;
    gtk_text_view_get_visible_rect(tv, &seen);
    gtk_text_view_get_iter_location(tv, &caret, &at);
    const bool in_sight = at.y >= seen.y && at.y + at.height <= seen.y + seen.height;
    const double down = std::clamp(static_cast<double>(at.y - seen.y) / std::max(1, seen.height - at.height), 0.0, 1.0);
    gtk_text_view_get_line_at_y(tv, &line, seen.y, nullptr);

    const std::size_t to = core::place_after(was, edits, bytes(caret));
    const std::size_t from = core::place_after(was, edits, bytes(other));
    const std::size_t top = core::place_after(was, edits, bytes(line));
    // GTK is slow at very many edits, and at any in a very long line.
    if (edits.size() > 5000 || m->plain) apply(core::one_edit(was, edits));
    else apply(edits);

    const std::string now = text();
    const auto place = [&](std::size_t byte) {
        GtkTextIter it;
        const auto chars = std::count_if(now.begin(), now.begin() + static_cast<std::ptrdiff_t>(std::min(byte, now.size())),
                                         [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; });
        gtk_text_buffer_get_iter_at_offset(m->text(), &it, static_cast<int>(chars));
        return it;
    };
    const GtkTextIter a = place(to), b = place(from), t = place(top);
    gtk_text_buffer_select_range(m->text(), &a, &b);
    if (m->plain && core::longest_line(now) <= core::kLongLine) {   // JSON that was all on one line
        m->plain = false;
        auto* lang = gtk_source_buffer_get_language(m->buffer);
        gtk_source_buffer_set_language(m->buffer, nullptr);   // it may have given up on that line, for good
        gtk_source_buffer_set_language(m->buffer, lang);
        gtk_source_buffer_set_highlight_syntax(m->buffer, TRUE);
    }
    m->seeking = true;
    if (in_sight) { scroll_to_caret(down); return; }
    if (!m->top) m->top = gtk_text_buffer_create_mark(m->text(), nullptr, &t, TRUE);
    gtk_text_buffer_move_mark(m->text(), m->top, &t);
    m->goal = m->top;
    m->down = 0.0;
    scroll_to_goal();
}

void EditorPane::show_caret() {
    GdkRectangle seen, caret;
    const GtkTextIter it = m->caret();
    gtk_text_view_get_visible_rect(GTK_TEXT_VIEW(m->view), &seen);
    gtk_text_view_get_iter_location(GTK_TEXT_VIEW(m->view), &it, &caret);
    if (caret.y >= seen.y && caret.y + caret.height <= seen.y + seen.height && caret.x >= seen.x && caret.x <= seen.x + seen.width) return;
    m->seeking = true;
    scroll_to_caret();
}

}  // namespace naomi
