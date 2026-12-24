#include "EditorPane_source.hpp"

#include "OfferBox.hpp"

#include <glibmm/main.h>
#include <gtkmm/adjustment.h>

#include <algorithm>
#include <utility>

// EditorPane_offers.cpp -- what could be written next, offered under the caret. The
// rules are core/Completion's, the names a language server's, by way of the Shell.
//
// Typing never waits: a letter is in the text before anything here is done about it,
// and what is done then is to sift the names already here and to ask for others. An
// answer is about the text of a moment ago, and good all the same while the caret is
// still in the word it was asked for: nothing else has changed since, or the list
// would have been shut.

namespace naomi {

namespace {
constexpr gint64 kUnseen = 150 * 1000;      // µs: a Tab this soon after the list came up wasn't meant for it
constexpr std::size_t kClosers = 8;

std::string text_between(GtkTextBuffer* b, const GtkTextIter& from, const GtkTextIter& to) {
    char* s = gtk_text_buffer_get_text(b, &from, &to, TRUE);
    std::string out(s);
    g_free(s);
    return out;
}
}  // namespace

EditorPane::Source::Offering::Offering() = default;
EditorPane::Source::Offering::~Offering() = default;

void EditorPane::offer(const std::vector<std::string>& leads, const std::string& letters, bool able, bool by_itself) {
    auto& o = m->offers;
    o.leads = leads;
    o.letters = letters;
    o.able = able;
    o.by_itself = by_itself;
    if (!able) end_offers();
}

void EditorPane::end_offers() {
    auto& o = m->offers;
    o.soon.disconnect();
    o.ask.disconnect();
    o.open = o.waiting = o.again = o.typed = o.changed = false;
    o.marked = -1;
    if (o.box && o.box->get_visible()) o.box->popdown();
    o.shown.clear();
    o.all.clear();
}

void EditorPane::begin_offers(const GtkTextIter& start, bool asked) {
    end_offers();
    auto& o = m->offers;
    if (!o.start) o.start = gtk_text_buffer_create_mark(m->text(), nullptr, &start, TRUE);
    gtk_text_buffer_move_mark(m->text(), o.start, &start);
    o.open = true;
    o.asked = asked;
    o.refused = false;
}

bool EditorPane::complete() {   // Ctrl+Space
    auto& o = m->offers;
    GtkTextIter caret = m->caret(), line = caret;
    gtk_text_iter_set_line_offset(&line, 0);
    const auto wanted = core::wanted_at(text_between(m->text(), line, caret), o.leads, o.letters);
    if (!o.able || !wanted) return false;
    gtk_text_iter_backward_chars(&caret, wanted->length);
    begin_offers(caret, true);
    ask_offers();
    return o.open;
}

// The text or the caret is another than it was. Once for all that one key did.
void EditorPane::look_at_offers() {
    auto& o = m->offers;
    const bool typed = std::exchange(o.typed, false), changed = std::exchange(o.changed, false);
    if (!o.open && !(typed && o.by_itself)) return;
    GtkTextIter caret = m->caret(), line = caret, start = caret;
    gtk_text_iter_set_line_offset(&line, 0);
    const bool here = changed && o.able && gtk_widget_has_focus(GTK_WIDGET(m->view)) && !gtk_text_buffer_get_has_selection(m->text());
    const auto wanted = here ? core::wanted_at(text_between(m->text(), line, caret), o.leads, o.letters) : std::nullopt;
    if (!wanted) { end_offers(); return; }
    gtk_text_iter_backward_chars(&start, wanted->length);
    GtkTextIter was = start;
    if (o.start) gtk_text_buffer_get_iter_at_mark(m->text(), &was, o.start);
    const bool same = o.start && gtk_text_iter_equal(&was, &start);

    if (o.open && (!same || (!o.asked && !wanted->now && wanted->length == 0))) end_offers();
    if (!o.open) {
        const gunichar next = gtk_text_iter_get_char(&caret);
        const bool inside = next == '_' || g_unichar_isalnum(next);
        if (!typed || !o.by_itself || !wanted->now || inside || (same && o.refused) || m->in_words(line, caret)) return;
        begin_offers(start, false);
    }
    show_offers();
    ask_offers();
}

// One question at a time: were each to put off the last, a fast typist would never see
// an answer from a slow server.
void EditorPane::ask_offers() {
    auto& o = m->offers;
    if (o.waiting) { o.again = true; return; }
    const auto ask = [this] {
        auto& of = m->offers;
        GtkTextIter start;
        gtk_text_buffer_get_iter_at_mark(m->text(), &start, of.start);
        of.waiting = on_offer && on_offer(at(), gtk_text_iter_get_offset(&start));
        if (!of.waiting) end_offers();
        return false;
    };
    // All of the text goes with it, so in a big one it waits for a pause in the typing.
    const auto pause = static_cast<unsigned>(gtk_text_buffer_get_char_count(m->text()) >> 13);
    o.ask.disconnect();
    if (pause < 10) ask();
    else o.ask = Glib::signal_timeout().connect(ask, pause);
}

void EditorPane::set_offers(int from, const std::vector<core::Offer>& offers, bool ok) {
    auto& o = m->offers;
    if (!o.open || !o.waiting) return;
    o.waiting = false;
    if (o.soon.connected()) { o.soon.disconnect(); look_at_offers(); }   // a letter has come in that it doesn't know of yet
    if (!o.open) return;
    GtkTextIter start;
    gtk_text_buffer_get_iter_at_mark(m->text(), &start, o.start);
    if (ok && gtk_text_iter_get_offset(&start) == from) {
        // The one that was marked stays so, wherever it is now.
        const auto had = o.marked >= 0 ? std::optional(o.all[static_cast<std::size_t>(o.shown[static_cast<std::size_t>(o.marked)])]) : std::nullopt;
        o.all = offers;
        o.shown.clear();
        o.marked = -1;
        show_offers(had ? &*had : nullptr);
    }
    if (std::exchange(o.again, false)) ask_offers();
    // With nothing that fits it stays open all the same: a slip may be taken back.
    if (!o.open || !o.asked || o.waiting || o.ask.connected() || !o.all.empty()) return;
    end_offers();
    if (on_no_offers) on_no_offers();
}

void EditorPane::show_offers(const core::Offer* marked) {
    auto& o = m->offers;
    std::optional<core::Offer> kept;
    if (marked) kept = *marked;
    else if (o.marked >= 0) kept = o.all[static_cast<std::size_t>(o.shown[static_cast<std::size_t>(o.marked)])];
    GtkTextIter start;
    gtk_text_buffer_get_iter_at_mark(m->text(), &start, o.start);
    o.shown = core::sift(o.all, text_between(m->text(), start, m->caret()));
    o.marked = -1;
    for (std::size_t i = 0; kept && i < o.shown.size() && o.marked < 0; ++i) {
        const auto& x = o.all[static_cast<std::size_t>(o.shown[i])];
        if (x.put == kept->put && x.more == kept->more) o.marked = static_cast<int>(i);
    }
    if (o.shown.empty()) {
        if (o.box && o.box->get_visible()) o.box->popdown();
        return;
    }
    if (o.asked && o.marked < 0) o.marked = 0;
    if (!o.box) {
        o.box = std::make_unique<OfferBox>("shell.editor.offers");
        o.box->set_parent(*this);
        o.box->on_clicked = [this](int i) { take_offer(i); };
    }
    std::vector<const core::Offer*> all;
    for (const int i : o.shown) all.push_back(&o.all[static_cast<std::size_t>(i)]);
    if (!o.box->get_visible()) o.since = g_get_monotonic_time();
    const auto word = word_on_screen();
    if (word) o.box->show_offers(std::move(all), o.marked, *word);
    else end_offers();
}

// Where the word starts, in this pane; nothing if it is out of sight.
std::optional<Gdk::Rectangle> EditorPane::word_on_screen() const {
    auto* tv = GTK_TEXT_VIEW(m->view);
    GtkTextIter start;
    GdkRectangle at, seen;
    gtk_text_buffer_get_iter_at_mark(m->text(), &start, m->offers.start);
    gtk_text_view_get_iter_location(tv, &start, &at);
    gtk_text_view_get_visible_rect(tv, &seen);
    // Typed at the very bottom, it is about to be scrolled to: a line's grace.
    if (at.y + at.height < seen.y || at.y > seen.y + seen.height + at.height || at.x < seen.x - 1 || at.x > seen.x + seen.width) return std::nullopt;
    gtk_text_view_buffer_to_window_coords(tv, GTK_TEXT_WINDOW_WIDGET, at.x, at.y, &at.x, &at.y);
    return Gdk::Rectangle(at.x, at.y, 1, at.height);
}

void EditorPane::take_offer(int which) {
    auto& o = m->offers;
    if (!o.open || which < 0 || which >= static_cast<int>(o.shown.size())) return;
    const core::Offer offer = o.all[static_cast<std::size_t>(o.shown[static_cast<std::size_t>(which)])];
    GtkTextIter start, end = m->caret();
    gtk_text_buffer_get_iter_at_mark(m->text(), &start, o.start);
    end_offers();

    GtkTextIter line = start, line_end = end;
    gtk_text_iter_set_line_offset(&line, 0);
    if (!gtk_text_iter_ends_line(&line_end)) gtk_text_iter_forward_to_line_end(&line_end);
    const auto t = core::taken(offer, text_between(m->text(), line, start), text_between(m->text(), end, line_end));
    const int from = gtk_text_iter_get_offset(&start);
    const bool adds = !offer.adds.empty() && offer.adds_at + offer.adds_over <= from;
    const Still s = still();

    o.busy = true;
    gtk_text_buffer_begin_user_action(m->text());   // one Ctrl+Z, the #include or import with it
    gtk_text_iter_forward_chars(&end, t.over);
    gtk_text_buffer_delete(m->text(), &start, &end);
    gtk_text_buffer_insert(m->text(), &start, t.put.c_str(), static_cast<int>(t.put.size()));
    gtk_text_buffer_get_iter_at_offset(m->text(), &start, from + t.caret);
    gtk_text_buffer_place_cursor(m->text(), &start);
    if (t.closes) {
        if (o.closers.size() >= kClosers) { gtk_text_buffer_delete_mark(m->text(), o.closers.front()); o.closers.erase(o.closers.begin()); }
        o.closers.push_back(gtk_text_buffer_create_mark(m->text(), nullptr, &start, FALSE));
    }
    if (adds) {
        gtk_text_buffer_get_iter_at_offset(m->text(), &start, offer.adds_at);
        GtkTextIter over = start;
        gtk_text_iter_forward_chars(&over, offer.adds_over);
        gtk_text_buffer_delete(m->text(), &start, &over);
        gtk_text_buffer_insert(m->text(), &start, offer.adds.c_str(), static_cast<int>(offer.adds.size()));
    }
    gtk_text_buffer_end_user_action(m->text());
    o.busy = false;
    if (adds) hold(s); else show_caret();
    focus_text();
    if (adds && on_added) on_added(offer.adds_what);
    if (offer.kind == core::OfferKind::File && t.put.ends_with('/')) {   // a folder: and what is in it?
        const GtkTextIter caret = m->caret();
        begin_offers(caret, false);
        ask_offers();
    }
}

bool EditorPane::offer_key(guint key, bool plain, bool shift) {
    auto& o = m->offers;
    // The ")" that came with a function's name, when it is typed all the same.
    if (gdk_keyval_to_unicode(key) == ')') {
        for (auto* mark : o.closers) {
            GtkTextIter at, caret = m->caret();
            gtk_text_buffer_get_iter_at_mark(m->text(), &at, mark);
            if (!gtk_text_iter_equal(&at, &caret) || gtk_text_iter_get_char(&at) != ')' || gtk_text_buffer_get_has_selection(m->text())) continue;
            gtk_text_iter_forward_char(&at);
            gtk_text_buffer_place_cursor(m->text(), &at);
            gtk_text_buffer_delete_mark(m->text(), mark);
            std::erase(o.closers, mark);
            show_caret();
            return true;
        }
        return false;
    }
    if (!o.open || !plain || shift) return false;
    if (o.shown.empty()) {   // still being asked for
        if (key == GDK_KEY_Escape) { end_offers(); o.refused = true; }
        return false;
    }
    const int last = static_cast<int>(o.shown.size()) - 1;
    const auto mark = [&](int row) { o.marked = std::min(row, last); o.box->mark(o.marked); return true; };
    switch (key) {
        case GDK_KEY_Down: case GDK_KEY_KP_Down:           return mark(o.marked + 1);
        case GDK_KEY_Page_Down: case GDK_KEY_KP_Page_Down: return mark(o.marked + OfferBox::kRows);
        case GDK_KEY_Up: case GDK_KEY_KP_Up:
            if (o.marked < 0) { end_offers(); return false; }   // nobody has looked at the list: up, in the text
            return mark(o.marked - 1);
        case GDK_KEY_Page_Up: case GDK_KEY_KP_Page_Up:
            if (o.marked < 0) { end_offers(); return false; }
            return mark(std::max(0, o.marked - OfferBox::kRows));
        case GDK_KEY_Tab: case GDK_KEY_KP_Tab:
            if (!o.asked && o.marked < 0 && g_get_monotonic_time() - o.since < kUnseen) { end_offers(); return false; }
            take_offer(std::max(0, o.marked));
            return true;
        case GDK_KEY_Return: case GDK_KEY_KP_Enter:
            if (o.marked < 0) { end_offers(); return false; }   // a new line, as if there were no list
            take_offer(o.marked);
            return true;
        case GDK_KEY_Escape:
            end_offers();
            o.refused = true;   // not again for this word
            return true;
        default: return false;
    }
}

void EditorPane::watch_offers() {
    auto& o = m->offers;
    o.look = [this] {
        auto& of = m->offers;
        if (of.busy || of.soon.connected()) return;
        of.soon = Glib::signal_idle().connect([this] { m->offers.soon.disconnect(); look_at_offers(); return false; }, Glib::PRIORITY_HIGH_IDLE);
    };
    const auto inserted = +[](GtkTextBuffer*, GtkTextIter*, const char* s, int bytes, gpointer at) {
        auto& of = *static_cast<Source::Offering*>(at);
        if (of.busy) return;
        of.changed = true;
        of.typed = g_utf8_strlen(s, bytes) == 1;
        if (of.open || of.typed) of.look();
    };
    const auto deleted = +[](GtkTextBuffer*, GtkTextIter*, GtkTextIter*, gpointer at) {
        auto& of = *static_cast<Source::Offering*>(at);
        of.changed = true;
        if (of.open) of.look();
    };
    const auto moved = +[](GtkTextBuffer*, GParamSpec*, gpointer at) {
        auto& of = *static_cast<Source::Offering*>(at);
        if (of.open) of.look();
    };
    const auto undoing = +[](GtkTextBuffer* b, gpointer at) {
        auto& of = *static_cast<Source::Offering*>(at);
        of.busy = true;
        for (auto* mark : std::exchange(of.closers, {})) gtk_text_buffer_delete_mark(b, mark);
    };
    const auto undone = +[](GtkTextBuffer*, gpointer pane) {
        auto& me = *static_cast<EditorPane*>(pane);
        me.m->offers.busy = false;
        me.end_offers();
    };
    m->signals.push_back(g_signal_connect_after(m->buffer, "insert-text", G_CALLBACK(inserted), &o));
    m->signals.push_back(g_signal_connect_after(m->buffer, "delete-range", G_CALLBACK(deleted), &o));
    m->signals.push_back(g_signal_connect(m->buffer, "notify::cursor-position", G_CALLBACK(moved), &o));
    for (const char* s : {"undo", "redo"}) {
        m->signals.push_back(g_signal_connect(m->buffer, s, G_CALLBACK(undoing), &o));
        m->signals.push_back(g_signal_connect_after(m->buffer, s, G_CALLBACK(undone), this));
    }

    // Before the view, which would make a new line of an Enter.
    o.keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(o.keys, GTK_PHASE_CAPTURE);
    const auto pressed = +[](GtkEventControllerKey*, guint key, guint, GdkModifierType state, gpointer pane) -> gboolean {
        return static_cast<EditorPane*>(pane)->offer_key(key, (state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK)) == 0, (state & GDK_SHIFT_MASK) != 0);
    };
    g_signal_connect(o.keys, "key-pressed", G_CALLBACK(pressed), this);
    gtk_widget_add_controller(GTK_WIDGET(m->view), o.keys);
    o.focus = gtk_event_controller_focus_new();
    g_signal_connect_swapped(o.focus, "leave", G_CALLBACK(+[](EditorPane* pane) { pane->end_offers(); }), this);
    gtk_widget_add_controller(GTK_WIDGET(m->view), o.focus);
    o.scrolled = get_vadjustment()->signal_value_changed().connect([this] {
        auto& of = m->offers;
        if (!of.box || !of.box->get_visible()) return;
        if (const auto word = word_on_screen()) of.box->set_pointing_to(*word);
        else end_offers();
    });
}

void EditorPane::unwatch_offers() {
    auto& o = m->offers;
    end_offers();
    o.scrolled.disconnect();
    gtk_widget_remove_controller(GTK_WIDGET(m->view), o.keys);
    gtk_widget_remove_controller(GTK_WIDGET(m->view), o.focus);
    if (o.box) o.box->unparent();
    o.box.reset();
}

}  // namespace naomi
