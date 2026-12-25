#include "EditorPane_source.hpp"

#include "Log.hpp"
#include "core/Formatters.hpp"   // indent_of
#include "core/About.hpp"
#include "core/Completion.hpp"
#include "core/Languages.hpp"
#include "core/ProjectFile.hpp"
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
GdkRGBA g_new, g_changed, g_gone, g_dim, g_warning, g_stop;   // and the margin's

// ── The margin: a strip between the line numbers and the text ──────────────
struct Margin {
    GtkSourceGutterRenderer parent;
    const std::vector<core::LineChange>* changes;   // the pane's, in order
};
struct MarginClass { GtkSourceGutterRendererClass parent; };
G_DEFINE_TYPE(Margin, margin, GTK_SOURCE_TYPE_GUTTER_RENDERER)

constexpr int kMargin = 7, kBar = 4;

// Where a line is, in whole pixels. Both ends are rounded, so bars on lines that touch still touch.
void line_at(GtkSourceGutterLines* lines, guint at, GtkSourceGutterRendererAlignmentMode mode, int& y, int& height) {
#if GTK_SOURCE_CHECK_VERSION(5, 16, 0)
    double top = 0, tall = 0;
    gtk_source_gutter_lines_get_line_extent(lines, at, mode, &top, &tall);
    y = static_cast<int>(std::lround(top));
    height = static_cast<int>(std::lround(top + tall)) - y;
#else   // the older call, deprecated since
    gtk_source_gutter_lines_get_line_yrange(lines, at, mode, &y, &height);
#endif
}

void margin_line(GtkSourceGutterRenderer* self, GtkSnapshot* snapshot, GtkSourceGutterLines* lines, guint at) {
    const auto* changes = reinterpret_cast<Margin*>(self)->changes;
    if (!changes || changes->empty()) return;
    const int line = static_cast<int>(at) + 1;
    // The last one that starts here or above; one of no lines may share it with the next.
    auto it = std::upper_bound(changes->begin(), changes->end(), line, [](int l, const core::LineChange& c) { return l < c.line; });
    int y = 0, height = 0;
    line_at(lines, at, GTK_SOURCE_GUTTER_RENDERER_ALIGNMENT_MODE_CELL, y, height);
    const auto draw = [&](const GdkRGBA& colour, int top, int wide, int tall) {
        const graphene_rect_t r = GRAPHENE_RECT_INIT(0.0f, static_cast<float>(top), static_cast<float>(wide), static_cast<float>(tall));
        gtk_snapshot_append_color(snapshot, &colour, &r);
    };
    const auto gap = [&](int top) { draw(g_gone, top, kMargin, 5); };
    if (it != changes->end() && it->lines == 0 && it->line == line + 1 &&   // taken off the end: there is no line below to say it
        line == gtk_text_buffer_get_line_count(GTK_TEXT_BUFFER(gtk_source_gutter_renderer_get_buffer(self))))
        gap(y + height - 5);
    if (it == changes->begin()) return;
    --it;
    if (it->lines == 0) { if (it->line == line) gap(y); }
    else if (line < it->line + it->lines) draw(it->gone > 0 ? g_changed : g_new, y, kBar, height);
}

void margin_init(Margin*) {}
void margin_class_init(MarginClass* c) { c->parent.snapshot_line = margin_line; }

// ── The dots left of the numbers: lines with something wrong ───────────────
struct Dots {
    GtkSourceGutterRenderer parent;
    const std::function<std::vector<std::pair<int, core::Severity>>()>* ask;   // the pane's: the lines, from 0, in order
    std::vector<std::pair<int, core::Severity>>* lines;                        // as of this drawing
};
struct DotsClass { GtkSourceGutterRendererClass parent; };
G_DEFINE_TYPE(Dots, dots, GTK_SOURCE_TYPE_GUTTER_RENDERER)

constexpr int kDots = 14;

void dots_begin(GtkSourceGutterRenderer* self, GtkSourceGutterLines*) {
    auto* d = reinterpret_cast<Dots*>(self);
    *d->lines = d->ask ? (*d->ask)() : std::vector<std::pair<int, core::Severity>>{};
}

void dots_line(GtkSourceGutterRenderer* self, GtkSnapshot* snapshot, GtkSourceGutterLines* lines, guint at) {
    const auto& all = *reinterpret_cast<Dots*>(self)->lines;
    auto worst = core::Severity::Note;   // which has no dot
    for (auto it = std::lower_bound(all.begin(), all.end(), static_cast<int>(at), [](const auto& l, int n) { return l.first < n; });
         it != all.end() && it->first == static_cast<int>(at); ++it) worst = std::min(worst, it->second);
    if (worst == core::Severity::Note) return;
    int y = 0, height = 0;
    line_at(lines, at, GTK_SOURCE_GUTTER_RENDERER_ALIGNMENT_MODE_FIRST, y, height);
    const bool error = worst == core::Severity::Error;   // round, or a small square: not only by its colour
    const float size = error ? 8.0f : 6.0f;
    const graphene_rect_t r = GRAPHENE_RECT_INIT((kDots - size) / 2, static_cast<float>(y) + (static_cast<float>(height) - size) / 2, size, size);
    GskRoundedRect round;
    gsk_rounded_rect_init_from_rect(&round, &r, error ? size / 2 : 1.0f);
    gtk_snapshot_push_rounded_clip(snapshot, &round);
    gtk_snapshot_append_color(snapshot, error ? &g_gone : &g_warning, &r);
    gtk_snapshot_pop(snapshot);
}

void dots_init(Dots* d) { d->lines = new std::vector<std::pair<int, core::Severity>>; }
void dots_finalize(GObject* self) {
    delete reinterpret_cast<Dots*>(self)->lines;
    G_OBJECT_CLASS(dots_parent_class)->finalize(self);
}
void dots_class_init(DotsClass* c) {
    c->parent.begin = dots_begin;
    c->parent.snapshot_line = dots_line;
    G_OBJECT_CLASS(c)->finalize = dots_finalize;
}

// ── The breakpoints, left of the dots: a click sets one, or takes it away ──
struct StopStrip {
    GtkSourceGutterRenderer parent;
    EditorPane::Source* pane;
    const std::function<void(int)>* clicked;
};
struct StopStripClass { GtkSourceGutterRendererClass parent; };
G_DEFINE_TYPE(StopStrip, stop_strip, GTK_SOURCE_TYPE_GUTTER_RENDERER)

constexpr int kStops = 18;

void stop_strip_begin(GtkSourceGutterRenderer* self, GtkSourceGutterLines*) {
    if (auto* pane = reinterpret_cast<StopStrip*>(self)->pane) pane->look_at_stops();
}

void stop_strip_line(GtkSourceGutterRenderer* self, GtkSnapshot* snapshot, GtkSourceGutterLines* lines, guint at) {
    const auto* pane = reinterpret_cast<StopStrip*>(self)->pane;
    if (!pane) return;
    const int line = static_cast<int>(at);
    const auto stop = pane->stop_lines.find(line);
    const bool set = stop != pane->stop_lines.end(), stands = line == pane->stand_line;
    const bool under = gtk_source_gutter_lines_is_prelit(lines, at);
    if (!set && !stands && !under) return;
    int y = 0, height = 0;
    line_at(lines, at, GTK_SOURCE_GUTTER_RENDERER_ALIGNMENT_MODE_FIRST, y, height);
    const float middle = static_cast<float>(y) + static_cast<float>(height) / 2;
    if (set || under) {   // full, or a ring where the program has no code; faint under the mouse
        constexpr float size = 13;
        const graphene_rect_t r = GRAPHENE_RECT_INIT((kStops - size) / 2, middle - size / 2, size, size);
        GskRoundedRect round;
        gsk_rounded_rect_init_from_rect(&round, &r, size / 2);
        GdkRGBA colour = g_stop;
        if (!set) colour.alpha = 0.35f;
        if (set && !stop->second) {
            const float wide[4] = {2, 2, 2, 2};
            const GdkRGBA all[4] = {colour, colour, colour, colour};
            gtk_snapshot_append_border(snapshot, &round, wide, all);
        } else {
            gtk_snapshot_push_rounded_clip(snapshot, &round);
            gtk_snapshot_append_color(snapshot, &colour, &r);
            gtk_snapshot_pop(snapshot);
        }
    }
    if (!stands) return;
    // An arrow, of thin bars. On a breakpoint it is a smaller one, inside it.
    const GdkRGBA colour = pane->stand_here ? g_warning : g_dim;
    const int half = set ? 4 : 6;
    for (int i = -2 * half; i < 2 * half; ++i) {   // half a pixel: a sharp screen has them
        const float wide = (static_cast<float>(half) - std::abs(static_cast<float>(i) + 0.5f) / 2) * 1.5f;
        const graphene_rect_t r = GRAPHENE_RECT_INIT((kStops - static_cast<float>(half) * 1.5f) / 2 + 0.5f, std::round(middle) + static_cast<float>(i) / 2, wide, 0.5f);
        gtk_snapshot_append_color(snapshot, &colour, &r);
    }
}

gboolean stop_strip_clickable(GtkSourceGutterRenderer*, GtkTextIter*, GdkRectangle*) { return TRUE; }
void stop_strip_click(GtkSourceGutterRenderer* self, GtkTextIter* at, GdkRectangle*, guint button, GdkModifierType, gint presses) {
    const auto* clicked = reinterpret_cast<StopStrip*>(self)->clicked;
    if (button == GDK_BUTTON_PRIMARY && presses == 1 && clicked && *clicked) (*clicked)(gtk_text_iter_get_line(at) + 1);
}
void stop_strip_init(StopStrip*) {}
void stop_strip_class_init(StopStripClass* c) {
    c->parent.begin = stop_strip_begin;
    c->parent.snapshot_line = stop_strip_line;
    c->parent.query_activatable = stop_strip_clickable;
    c->parent.activate = stop_strip_click;
}

// ── A comparison's line numbers: its file's, and none beside a gap ─────────
struct Numbers {
    GtkSourceGutterRendererText parent;
    const std::vector<int>* of;                     // the pane's, one for a row
};
struct NumbersClass { GtkSourceGutterRendererTextClass parent; };
G_DEFINE_TYPE(Numbers, numbers, GTK_SOURCE_TYPE_GUTTER_RENDERER_TEXT)

void numbers_line(GtkSourceGutterRenderer* self, GtkSourceGutterLines*, guint at) {
    const auto* of = reinterpret_cast<Numbers*>(self)->of;
    const int n = of && at < of->size() ? (*of)[at] : 0;
    gtk_source_gutter_renderer_text_set_text(GTK_SOURCE_GUTTER_RENDERER_TEXT(self), n ? std::to_string(n).c_str() : "", -1);
}

void numbers_measure(GtkWidget* self, GtkOrientation way, int, int* least, int* natural, int*, int*) {
    *least = *natural = 0;
    if (way == GTK_ORIENTATION_VERTICAL) return;
    const auto* of = reinterpret_cast<Numbers*>(self)->of;
    const int most = of && !of->empty() ? *std::max_element(of->begin(), of->end()) : 0;
    const std::string widest(std::max<std::size_t>(std::to_string(most).size(), 2), '0');
    gtk_source_gutter_renderer_text_measure(GTK_SOURCE_GUTTER_RENDERER_TEXT(self), widest.c_str(), least, nullptr);
    *natural = *least += 12;
}

void numbers_init(Numbers*) {}
void numbers_class_init(NumbersClass* c) {
    GTK_SOURCE_GUTTER_RENDERER_CLASS(c)->query_data = numbers_line;
    GTK_WIDGET_CLASS(c)->measure = numbers_measure;
}

// ── The view: GtkSourceView, and behind a comparison's text its colours ────
// Not as tags: GTK paints no background for a line with nothing in it.
struct CodeView {
    GtkSourceView parent;
    const core::CompareSide* side;                  // the pane's
    const bool* newer;
    EditorPane::Source* pane;                       // it may have a line where a program stands
};
struct CodeViewClass { GtkSourceViewClass parent; };
G_DEFINE_TYPE(CodeView, code_view, GTK_SOURCE_TYPE_VIEW)

GdkRGBA thin(GdkRGBA colour, float alpha) {   // so that the code can be read through it
    colour.alpha = alpha;
    return colour;
}

void code_view_layer(GtkTextView* self, GtkTextViewLayer layer, GtkSnapshot* snapshot) {
    GTK_TEXT_VIEW_CLASS(code_view_parent_class)->snapshot_layer(self, layer, snapshot);
    const auto* view = reinterpret_cast<CodeView*>(self);
    if (layer == GTK_TEXT_VIEW_LAYER_BELOW_TEXT && view->pane && view->pane->stand) {
        GdkRectangle seen;
        GtkTextIter at;
        int y = 0, height = 0;
        gtk_text_view_get_visible_rect(self, &seen);
        gtk_text_buffer_get_iter_at_mark(view->pane->text(), &at, view->pane->stand);
        gtk_text_view_get_line_yrange(self, &at, &y, &height);
        const GdkRGBA colour = thin(view->pane->stand_here ? g_warning : g_dim, 0.20f);
        const int left = gtk_text_view_get_left_margin(self);
        const graphene_rect_t r = GRAPHENE_RECT_INIT(static_cast<float>(seen.x - left), static_cast<float>(y), static_cast<float>(seen.width + 2 * left), static_cast<float>(height));
        gtk_snapshot_append_color(snapshot, &colour, &r);
    }
    if (layer != GTK_TEXT_VIEW_LAYER_BELOW_TEXT || !view->side || view->side->kinds.empty()) return;
    GdkRectangle seen;
    GtkTextIter it;
    gtk_text_view_get_visible_rect(self, &seen);
    gtk_text_view_get_line_at_y(self, &it, seen.y, nullptr);
    for (;;) {
        int y = 0, height = 0;
        gtk_text_view_get_line_yrange(self, &it, &y, &height);
        const auto row = static_cast<std::size_t>(gtk_text_iter_get_line(&it));
        if (y > seen.y + seen.height || row >= view->side->kinds.size()) return;
        const auto kind = view->side->kinds[row];
        if (kind != core::RowKind::Same) {
            const GdkRGBA colour = kind == core::RowKind::Changed ? thin(g_changed, 0.14f)
                                 : kind == core::RowKind::Gap     ? thin(g_dim, 0.20f)
                                                                  : thin(*view->newer ? g_new : g_gone, 0.18f);
            const int left = gtk_text_view_get_left_margin(self);
            const graphene_rect_t r = GRAPHENE_RECT_INIT(static_cast<float>(seen.x - left), static_cast<float>(y),
                                                         static_cast<float>(seen.width + 2 * left), static_cast<float>(height));
            gtk_snapshot_append_color(snapshot, &colour, &r);
        }
        // On its way to an empty last line this says no, and is there all the same.
        if (!gtk_text_iter_forward_line(&it) && gtk_text_iter_get_line(&it) == static_cast<int>(row)) return;
    }
}

void code_view_init(CodeView*) {}
void code_view_class_init(CodeViewClass* c) { GTK_TEXT_VIEW_CLASS(c)->snapshot_layer = code_view_layer; }

void call(gpointer slot) {
    const auto& f = *static_cast<std::function<void()>*>(slot);
    if (f) f();
}

}  // namespace

EditorPane::EditorPane(std::string_view name)
    : widgets::ScrolledWindow(name), m(std::make_unique<Source>()) {
    gtk_source_init();
    m->buffer = gtk_source_buffer_new(nullptr);
    m->view = GTK_SOURCE_VIEW(g_object_new(code_view_get_type(), "buffer", m->buffer, nullptr));   // holds its own ref; ours goes in ~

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
    m->margin = GTK_WIDGET(g_object_new(margin_get_type(), nullptr));
    reinterpret_cast<Margin*>(m->margin)->changes = &m->changes;
    gtk_widget_set_size_request(m->margin, kMargin, -1);
    gtk_source_gutter_insert(gtk_source_view_get_gutter(m->view, GTK_TEXT_WINDOW_LEFT), GTK_SOURCE_GUTTER_RENDERER(m->margin), 0);
    m->strip = GTK_WIDGET(g_object_new(dots_get_type(), nullptr));
    reinterpret_cast<Dots*>(m->strip)->ask = &m->fault_lines;
    gtk_widget_set_size_request(m->strip, kDots, -1);
    gtk_widget_set_visible(m->strip, FALSE);
    gtk_source_gutter_insert(gtk_source_view_get_gutter(m->view, GTK_TEXT_WINDOW_LEFT), GTK_SOURCE_GUTTER_RENDERER(m->strip), -50);
    m->stop_strip = GTK_WIDGET(g_object_new(stop_strip_get_type(), nullptr));
    reinterpret_cast<StopStrip*>(m->stop_strip)->pane = m.get();
    reinterpret_cast<StopStrip*>(m->stop_strip)->clicked = &on_stop;
    gtk_widget_set_size_request(m->stop_strip, kStops, -1);
    gtk_widget_set_visible(m->stop_strip, FALSE);
    gtk_source_gutter_insert(gtk_source_view_get_gutter(m->view, GTK_TEXT_WINDOW_LEFT), GTK_SOURCE_GUTTER_RENDERER(m->stop_strip), -60);
    reinterpret_cast<CodeView*>(m->view)->pane = m.get();
    show_faults();
    watch_names();
    watch_offers();
    settle_indent();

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

    signal_map().connect([this] { rewrap(); });
    m->sized = get_vadjustment()->signal_changed().connect([this] {
        settle();
        if (m->driven < 0 && on_scroll) on_scroll();   // it has a size now, or another
    });
    m->scrolled = get_vadjustment()->signal_value_changed().connect([this] {
        if (std::abs(get_vadjustment()->get_value() - m->driven) < 1) return;
        m->driven = -1;
        if (on_scroll) on_scroll();
    });
    const auto stop = [this] { m->seeking = false; };
    auto keys = Gtk::EventControllerKey::create();
    keys->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    // Not Alt or Ctrl by itself: with what follows it may be a key that keeps the place, as Alt+Z does.
    keys->signal_key_pressed().connect([stop, k = keys.get()](guint, guint, Gdk::ModifierType) {
        auto* event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(k->gobj()));
        if (!event || !gdk_key_event_is_modifier(event)) stop();
        return false;
    }, false);
    add_controller(keys);
    auto wheel = Gtk::EventControllerScroll::create();
    wheel->set_flags(Gtk::EventControllerScroll::Flags::BOTH_AXES);
    wheel->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    wheel->signal_scroll().connect([this, stop, w = wheel.get()](double, double dy) {
        if ((w->get_current_event_state() & Gdk::ModifierType::CONTROL_MASK) != Gdk::ModifierType::CONTROL_MASK) { stop(); return false; }
        m->turned += w->get_unit() == Gdk::ScrollUnit::SURFACE ? dy / 40 : dy;   // a touchpad counts in pixels
        const int steps = static_cast<int>(m->turned);
        m->turned -= steps;
        if (steps != 0 && on_zoom) on_zoom(-steps);
        return true;
    }, false);
    add_controller(wheel);
    auto press = Gtk::GestureClick::create();
    press->set_button(0);   // any
    press->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    press->signal_pressed().connect([stop](int, double, double) { stop(); });
    add_controller(press);

    // Where a word is cut, Pango would draw a hyphen that isn't in the file.
    m->no_hyphens = gtk_text_buffer_create_tag(m->text(), nullptr, "insert-hyphens", FALSE, nullptr);
    const auto inserted = +[](GtkTextBuffer* buffer, GtkTextIter* end, char* text, int bytes, gpointer tag) {
        GtkTextIter start = *end;
        gtk_text_iter_backward_chars(&start, static_cast<int>(g_utf8_strlen(text, bytes)));
        gtk_text_buffer_apply_tag(buffer, GTK_TEXT_TAG(tag), &start, end);
    };
    m->signals.push_back(g_signal_connect_after(m->buffer, "insert-text", G_CALLBACK(inserted), m->no_hyphens));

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
    m->sized.disconnect();      // GTK may still be measuring the view, and says so after we have gone
    m->scrolled.disconnect();
    m->settle_soon.disconnect();
    m->undone.disconnect();
    m->rest.disconnect();
    unwatch_offers();
    reinterpret_cast<StopStrip*>(m->stop_strip)->pane = nullptr;   // the view may outlive us by a moment
    reinterpret_cast<StopStrip*>(m->stop_strip)->clicked = nullptr;
    reinterpret_cast<CodeView*>(m->view)->pane = nullptr;
    if (m->bubble) {
        g_signal_handlers_disconnect_by_data(m->bubble, this);
        gtk_widget_unparent(m->bubble);
    }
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
    gdk_rgba_parse(&g_new, p.at("code_good").c_str());
    gdk_rgba_parse(&g_changed, p.at("code_type").c_str());
    gdk_rgba_parse(&g_gone, p.at("code_bad").c_str());
    gdk_rgba_parse(&g_dim, p.at("code_dim").c_str());
    gdk_rgba_parse(&g_stop, p.at("accent").c_str());
    gdk_rgba_parse(&g_warning, p.at("code_string").c_str());   // as in the build panel
    return ours;
}

void EditorPane::wear() {
    if (g_scheme) gtk_source_buffer_set_style_scheme(m->buffer, g_scheme);
    gtk_widget_queue_draw(m->margin);
    gtk_widget_queue_draw(m->stop_strip);
    colour_side();
    colour_faults();
    gtk_widget_queue_draw(GTK_WIDGET(m->view));
}

GdkRGBA EditorPane::Source::mark_colour() { return thin(g_changed, 0.32f); }
GdkRGBA EditorPane::Source::fault_colour(core::Severity s) { return s == core::Severity::Error ? g_gone : s == core::Severity::Warning ? g_warning : g_dim; }

void EditorPane::show_side(const core::CompareSide& side, bool newer, bool plain) {
    const bool first = m->side.numbers.empty();
    m->side = side;
    m->newer = newer;
    if (first) {
        gtk_text_view_set_editable(GTK_TEXT_VIEW(m->view), FALSE);
        gtk_text_view_set_accepts_tab(GTK_TEXT_VIEW(m->view), FALSE);   // Tab goes to the other side
        gtk_source_view_set_highlight_current_line(m->view, FALSE);     // it would hide the colours
        gtk_source_view_set_show_line_numbers(m->view, FALSE);
        gtk_source_buffer_set_highlight_matching_brackets(m->buffer, FALSE);
        reinterpret_cast<CodeView*>(m->view)->side = &m->side;
        reinterpret_cast<CodeView*>(m->view)->newer = &m->newer;
        m->numbers = GTK_WIDGET(g_object_new(numbers_get_type(), "xalign", 1.0, "xpad", 6, nullptr));
        reinterpret_cast<Numbers*>(m->numbers)->of = &m->side.numbers;
        gtk_source_gutter_insert(gtk_source_view_get_gutter(m->view, GTK_TEXT_WINDOW_LEFT), GTK_SOURCE_GUTTER_RENDERER(m->numbers), -10);
        copy_without_gaps();
    }
    gtk_widget_queue_resize(m->numbers);
    load(side.text, plain);
    tag_side();
}

void EditorPane::set_changes(const std::vector<core::LineChange>& changes) {
    if (changes == m->changes) return;
    m->changes = changes;
    gtk_widget_queue_draw(m->margin);
}

void EditorPane::load(const std::string& text, bool plain) {
    m->plain = plain;
    settle_wrap();
    m->seeking = false;
    end_offers();
    set_faults({});
    set_stops({});   // they are the old text's; the Shell gives them again
    stand_at(0);
    gtk_source_buffer_set_language(m->buffer, nullptr);   // don't colour the old text on its way out
    gtk_text_buffer_begin_irreversible_action(m->text());
    gtk_text_buffer_set_text(m->text(), text.c_str(), static_cast<int>(text.size()));
    gtk_text_buffer_end_irreversible_action(m->text());

    GtkTextIter top;
    gtk_text_buffer_get_start_iter(m->text(), &top);
    gtk_text_buffer_place_cursor(m->text(), &top);
    gtk_text_buffer_set_modified(m->text(), FALSE);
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
        std::string name = std::filesystem::path(path).filename().string();
        if (core::is_project_file(path)) name += ".json";   // that is what it is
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

std::string id_of(GtkSourceLanguage* lang) { return lang ? gtk_source_language_get_id(lang) : ""; }
}  // namespace

const std::vector<std::pair<std::string, std::string>>& EditorPane::languages() {
    static const auto all = [] {
        std::vector<std::pair<std::string, std::string>> out;
        auto* mgr = gtk_source_language_manager_get_default();
        for (auto* id = gtk_source_language_manager_get_language_ids(mgr); id && *id; ++id) {
            auto* lang = gtk_source_language_manager_get_language(mgr, *id);
            if (lang && !gtk_source_language_get_hidden(lang)) out.emplace_back(gtk_source_language_get_name(lang), *id);
        }
        std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return g_utf8_collate(a.first.c_str(), b.first.c_str()) < 0; });
        return out;
    }();
    return all;
}

void EditorPane::set_language_for(const std::string& path, const std::string& chosen) {
    const std::string all = text();
    auto* lang = language_of(path, all);
    m->chosen = chosen;
    if (chosen == core::Languages::kPlain) lang = nullptr;
    else if (!chosen.empty())   // one this GtkSourceView hasn't heard of: the name, then
        if (auto* hand = gtk_source_language_manager_get_language(gtk_source_language_manager_get_default(), chosen.c_str())) lang = hand;
    gtk_source_buffer_set_highlight_syntax(m->buffer, !m->plain);   // first, or it starts on the long lines
    gtk_source_buffer_set_language(m->buffer, lang);
    m->has_tabs = core::indents_with_tabs(all);
    m->spaces = core::indent_of(all).value_or(0);
    settle_indent();
}

void EditorPane::set_rules(const core::EditorRules& rules, const core::Indent& usual) {
    if (m->rules == rules && m->usual == usual) return;
    m->rules = rules;
    m->usual = usual;
    settle_indent();
}

core::Indent EditorPane::indent() const { return m->indent; }

void EditorPane::settle_indent() {
    // A Makefile with spaces is broken, so its tabs are not a matter of taste.
    m->indent = core::indent_for(m->rules, language_id() == "makefile", m->has_tabs, m->usual, m->spaces);
    gtk_source_view_set_tab_width(m->view, static_cast<guint>(m->indent.tab_width));
    gtk_source_view_set_indent_width(m->view, m->indent.width);
    gtk_source_view_set_insert_spaces_instead_of_tabs(m->view, !m->indent.tabs);
}

std::string EditorPane::language() const {
    auto* lang = gtk_source_buffer_get_language(m->buffer);
    return lang ? gtk_source_language_get_name(lang) : "Plain text";
}

std::string EditorPane::language_id() const { return id_of(gtk_source_buffer_get_language(m->buffer)); }
std::string EditorPane::language_by_name(const std::string& path) const { return id_of(language_of(path, text())); }
const std::string& EditorPane::chosen_language() const { return m->chosen; }

core::CommentMarks EditorPane::comment_marks() const {
    core::CommentMarks marks;
    auto* lang = gtk_source_buffer_get_language(m->buffer);
    if (!lang) return marks;
    const auto say = [lang](const char* what) {
        const char* s = gtk_source_language_get_metadata(lang, what);
        std::string mark = s ? s : "";
        if (const auto at = mark.find("\\u0020"); at != std::string::npos) mark.resize(at);   // reStructuredText's, as it is in its file
        return mark;
    };
    marks = {say("line-comment-start"), say("block-comment-start"), say("block-comment-end")};
    if (marks.open.empty() || marks.close.empty()) marks.open = marks.close = "";
    if (language_id() == "pkgconfig") marks.line = "#";   // its file forgets to say
    return marks;
}

void EditorPane::recolour() {
    auto* lang = gtk_source_buffer_get_language(m->buffer);
    gtk_source_buffer_set_language(m->buffer, nullptr);   // it may have given up on a long line, for good
    gtk_source_buffer_set_language(m->buffer, lang);
    gtk_source_buffer_set_highlight_syntax(m->buffer, TRUE);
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

bool EditorPane::Source::in_words(const GtkTextIter& line, const GtkTextIter& at) const {
    GtkTextIter last = at;
    if (!gtk_text_iter_backward_char(&last)) return false;
    char* s = gtk_text_buffer_get_text(text(), &line, &at, TRUE);
    const bool dollar = core::after_dollar(s);   // in a shell's string that is a name all the same
    const std::string id = id_of(gtk_source_buffer_get_language(buffer));
    const bool directive = *g_strchug(s) == '#' && id != "sh" && !id.starts_with("python");   // there it is a comment
    g_free(s);
    gtk_source_buffer_ensure_highlight(buffer, &line, &at);   // it is about a letter just typed
    return !directive && (gtk_source_buffer_iter_has_context_class(buffer, &last, "comment") || (gtk_source_buffer_iter_has_context_class(buffer, &last, "string") && !(dollar && id == "sh")));
}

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

std::string EditorPane::library_version() {
    return core::version_text(gtk_source_get_major_version(), gtk_source_get_minor_version(), gtk_source_get_micro_version());
}

}  // namespace naomi
