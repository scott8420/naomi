#include "EditorPane_source.hpp"
#include "core/Diff.hpp"
#include "core/TextFile.hpp"

#include <glibmm/main.h>
#include <gtkmm/adjustment.h>

#include <algorithm>
#include <cmath>

// EditorPane_text.cpp -- the half of EditorPane that is any text view's: going
// places, scrolling, the selection, and changing the text.

namespace naomi {

std::size_t EditorPane::Source::byte_of(const GtkTextIter& to) const {
    GtkTextIter top;
    gtk_text_buffer_get_start_iter(text(), &top);
    char* s = gtk_text_buffer_get_text(text(), &top, &to, TRUE);
    const std::size_t n = std::string_view(s).size();
    g_free(s);
    return n;
}

GtkTextIter EditorPane::Source::at_byte(const std::string& all, std::size_t byte) const {
    GtkTextIter it;
    const auto chars = std::count_if(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(std::min(byte, all.size())),
                                     [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; });
    gtk_text_buffer_get_iter_at_offset(text(), &it, static_cast<int>(chars));
    return it;
}

// ── Going places ───────────────────────────────────────────────────────────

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
    // Without a height GTK works out a wrong place and stays there, though the bar
    // says otherwise: line 1 half out of sight. Later, then: settle() hears of its size.
    if (get_vadjustment()->get_page_size() <= 0) { m->seeking = true; return; }
    // By mark, not iter: that waits for what isn't measured. 1.0: sideways only as far as it must.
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

int EditorPane::lines() const { return gtk_text_buffer_get_line_count(m->text()); }

int EditorPane::column() const {
    const GtkTextIter it = m->caret();
    return gtk_text_iter_get_line_offset(&it) + 1;
}

void EditorPane::focus_text() { gtk_widget_grab_focus(GTK_WIDGET(m->view)); }

// ── The selection, and changing the text ───────────────────────────────────

std::string EditorPane::selected_line() const {
    GtkTextIter a, b;
    if (!gtk_text_buffer_get_selection_bounds(m->text(), &a, &b) || gtk_text_iter_get_line(&a) != gtk_text_iter_get_line(&b)) return {};
    char* s = gtk_text_buffer_get_text(m->text(), &a, &b, TRUE);
    std::string out(s);
    g_free(s);
    return out;
}

std::pair<std::size_t, std::size_t> EditorPane::selection() const {
    GtkTextIter a, b;
    gtk_text_buffer_get_selection_bounds(m->text(), &a, &b);
    return {m->byte_of(a), m->byte_of(b)};
}

core::Caret EditorPane::caret() const {
    GtkTextIter other;
    gtk_text_buffer_get_iter_at_mark(m->text(), &other, gtk_text_buffer_get_selection_bound(m->text()));
    return {m->byte_of(m->caret()), m->byte_of(other)};
}

void EditorPane::select(int line, int column, int length) {
    go_to(line, column);
    GtkTextIter a = m->caret(), b = a;
    gtk_text_iter_forward_chars(&b, length);
    gtk_text_buffer_select_range(m->text(), &a, &b);
}

void EditorPane::apply(const std::vector<core::Edit>& edits) {
    if (edits.empty()) return;
    end_offers();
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

void EditorPane::edit(const core::LineEdit& e) {
    if (e.edits.empty()) return;
    const std::string was = text();
    if (e.edits.size() > 5000 || m->plain) apply(core::one_edit(was, e.edits));   // as in reshape
    else apply(e.edits);
    const std::string now = text();
    const GtkTextIter at = m->at_byte(now, e.caret.at), other = m->at_byte(now, e.caret.other);
    gtk_text_buffer_select_range(m->text(), &at, &other);
    show_caret();
}

// What to hold still when lines change or grow: the caret, or, if it is out of
// sight, the top line. Says which, and how far down the view it is.
EditorPane::Still EditorPane::still() const {
    auto* tv = GTK_TEXT_VIEW(m->view);
    const GtkTextIter caret = m->caret();
    GdkRectangle seen, at;
    gtk_text_view_get_visible_rect(tv, &seen);
    gtk_text_view_get_iter_location(tv, &caret, &at);
    Still s;
    s.caret = at.y >= seen.y && at.y + at.height <= seen.y + seen.height;
    s.down = std::clamp(static_cast<double>(at.y - seen.y) / std::max(1, seen.height - at.height), 0.0, 1.0);
    GtkTextIter line;
    gtk_text_view_get_line_at_y(tv, &line, seen.y, nullptr);
    s.top = gtk_text_iter_get_line(&line);
    return s;
}

void EditorPane::hold(const Still& s) {
    m->seeking = true;
    if (s.caret) { scroll_to_caret(s.down); return; }
    GtkTextIter t;
    gtk_text_buffer_get_iter_at_line(m->text(), &t, s.top);
    if (!m->top) m->top = gtk_text_buffer_create_mark(m->text(), nullptr, &t, TRUE);
    gtk_text_buffer_move_mark(m->text(), m->top, &t);
    m->goal = m->top;
    m->down = 0.0;
    scroll_to_goal();
}

void EditorPane::resize(const std::function<void()>& change) {
    const bool on_its_way = m->seeking && m->goal;   // the last one hasn't settled: still to there
    const Still s = still();
    change();
    if (!on_its_way) hold(s);
}

void EditorPane::reshape(const std::vector<core::Edit>& edits) {
    if (edits.empty()) return;
    const std::string was = text();
    Still s = still();
    GtkTextIter caret = m->caret(), other, line;
    gtk_text_buffer_get_iter_at_mark(m->text(), &other, gtk_text_buffer_get_selection_bound(m->text()));
    gtk_text_buffer_get_iter_at_line(m->text(), &line, s.top);

    const std::size_t to = core::place_after(was, edits, m->byte_of(caret));
    const std::size_t from = core::place_after(was, edits, m->byte_of(other));
    const std::size_t top = core::place_after(was, edits, m->byte_of(line));
    // GTK is slow at very many edits, and at any in a very long line.
    if (edits.size() > 5000 || m->plain) apply(core::one_edit(was, edits));
    else apply(edits);

    const std::string now = text();
    const GtkTextIter a = m->at_byte(now, to), b = m->at_byte(now, from), t = m->at_byte(now, top);
    gtk_text_buffer_select_range(m->text(), &a, &b);
    if (m->plain && core::longest_line(now) <= core::kLongLine) {   // JSON that was all on one line
        m->plain = false;
        settle_wrap();
        recolour();
    }
    s.top = gtk_text_iter_get_line(&t);
    hold(s);
}

void EditorPane::wrap(bool on) {
    if (m->wrap == on) return;
    m->wrap = on;
    rewrap();
}

GtkWrapMode EditorPane::Source::wrapping() const { return wrap && !plain ? GTK_WRAP_WORD_CHAR : GTK_WRAP_NONE; }   // between words; a word wider than the window, between letters

void EditorPane::settle_wrap() { gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(m->view), m->wrapping()); }

// With the place kept, which only works in sight: GTK doesn't measure a tab that is
// behind another, and it came back at the end of its text. Those wait until they are shown.
void EditorPane::rewrap() {
    if (gtk_text_view_get_wrap_mode(GTK_TEXT_VIEW(m->view)) == m->wrapping()) return;
    if (get_vadjustment()->get_page_size() <= 0) settle_wrap();   // never shown yet: no place to keep
    else if (get_mapped()) resize([this] { settle_wrap(); });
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

// ── One side of a comparison ───────────────────────────────────────────────

namespace {
constexpr const char* kMark = "side-mark";
}  // namespace

void EditorPane::tag_side() {   // the parts of a line; whole rows are the view's to paint
    if (!gtk_text_tag_table_lookup(gtk_text_buffer_get_tag_table(m->text()), kMark)) gtk_text_buffer_create_tag(m->text(), kMark, nullptr);
    colour_side();
    for (const auto& mark : m->side.marks) {
        GtkTextIter a, b;
        gtk_text_buffer_get_iter_at_line_offset(m->text(), &a, mark.row - 1, mark.from);
        b = a;
        gtk_text_iter_forward_chars(&b, mark.length);
        gtk_text_buffer_apply_tag_by_name(m->text(), kMark, &a, &b);
    }
}

void EditorPane::colour_side() {
    auto* tag = gtk_text_tag_table_lookup(gtk_text_buffer_get_tag_table(m->text()), kMark);
    if (!tag) return;
    const GdkRGBA colour = Source::mark_colour();
    g_object_set(tag, "background-rgba", &colour, nullptr);
}

void EditorPane::copy_without_gaps() {
    const auto copy = +[](GtkWidget* view, gpointer pane) {
        const auto& me = *static_cast<EditorPane*>(pane)->m;
        GtkTextIter a, b;
        g_signal_stop_emission_by_name(view, "copy-clipboard");
        if (!gtk_text_buffer_get_selection_bounds(me.text(), &a, &b)) return;
        char* s = gtk_text_buffer_get_text(me.text(), &a, &b, TRUE);
        const std::string kept = core::without_gaps(me.side, s, gtk_text_iter_get_line(&a) + 1);
        g_free(s);
        gdk_clipboard_set_text(gtk_widget_get_clipboard(view), kept.c_str());
    };
    g_signal_connect(m->view, "copy-clipboard", G_CALLBACK(copy), this);
}

}  // namespace naomi
