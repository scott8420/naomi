#include "EditorPane_source.hpp"

#include <algorithm>
#include <optional>

// EditorPane_faults.cpp -- what a language server finds wrong with the text:
// underlined, with a dot beside the line, and in words where the mouse rests. Each
// is held by two marks, so it moves with its text until the server has looked again.

namespace naomi {

std::pair<int, int> EditorPane::Source::span(const Mark& f) const {
    GtkTextIter a, b;
    gtk_text_buffer_get_iter_at_mark(text(), &a, f.from);
    gtk_text_buffer_get_iter_at_mark(text(), &b, f.to);
    return {gtk_text_iter_get_offset(&a), gtk_text_iter_get_offset(&b)};
}

void EditorPane::check(bool on) { gtk_widget_set_visible(m->strip, on); }

void EditorPane::set_faults(const std::vector<core::Fault>& faults) {
    if (faults.empty() && m->faults.empty()) return;
    GtkTextIter a, b;
    gtk_text_buffer_get_bounds(m->text(), &a, &b);
    for (auto* tag : m->fault_tags) if (tag) gtk_text_buffer_remove_tag(m->text(), tag, &a, &b);
    for (const auto& f : m->faults) for (auto* mark : {f.from, f.to}) gtk_text_buffer_delete_mark(m->text(), mark);
    m->faults.clear();
    if (!m->fault_tags[0]) {   // the last one made is drawn over the others
        for (const auto s : {core::Severity::Note, core::Severity::Warning, core::Severity::Error})
            m->fault_tags[static_cast<int>(s)] = gtk_text_buffer_create_tag(m->text(), nullptr, "underline", PANGO_UNDERLINE_ERROR, nullptr);
        colour_faults();
    }
    for (const auto& f : faults) {
        gtk_text_buffer_get_iter_at_offset(m->text(), &a, f.from);
        gtk_text_buffer_get_iter_at_offset(m->text(), &b, f.to);
        // Typed right before it or after it is not part of it.
        m->faults.push_back({gtk_text_buffer_create_mark(m->text(), nullptr, &a, FALSE), gtk_text_buffer_create_mark(m->text(), nullptr, &b, TRUE),
                             f.severity, f.message, f.code});
        gtk_text_buffer_apply_tag(m->text(), m->fault_tags[static_cast<int>(f.severity)], &a, &b);
    }
    gtk_widget_queue_draw(m->strip);
}

void EditorPane::colour_faults() {
    for (const auto s : {core::Severity::Error, core::Severity::Warning, core::Severity::Note})
        if (auto* tag = m->fault_tags[static_cast<int>(s)]) {
            const GdkRGBA colour = Source::fault_colour(s);
            g_object_set(tag, "underline-rgba", &colour, nullptr);
        }
    gtk_widget_queue_draw(m->strip);
}

std::pair<int, int> EditorPane::faults() const {
    std::pair<int, int> n{0, 0};
    for (const auto& f : m->faults) {
        if (f.severity == core::Severity::Note) continue;
        if (const auto [from, to] = m->span(f); from < to) ++(f.severity == core::Severity::Error ? n.first : n.second);
    }
    return n;
}

std::optional<core::Fault> EditorPane::step_fault(int by) {
    GtkTextIter at = m->caret();
    const int here = gtk_text_iter_get_offset(&at);
    std::optional<core::Fault> next, round;   // the first beyond the caret; the first of all
    const auto look = [&](const Source::Mark& f) {
        const auto [from, to] = m->span(f);
        if (next || f.severity == core::Severity::Note || from >= to) return;
        const core::Fault found{f.severity, from, to, 0, f.message, f.code};
        if (!round) round = found;
        if (by > 0 ? from > here : from < here) next = found;
    };
    if (by > 0) std::for_each(m->faults.begin(), m->faults.end(), look);
    else std::for_each(m->faults.rbegin(), m->faults.rend(), look);
    auto found = next ? next : round;
    if (!found) return std::nullopt;
    gtk_text_buffer_get_iter_at_offset(m->text(), &at, found->from);
    found->line = gtk_text_iter_get_line(&at) + 1;
    go_to(found->line, gtk_text_iter_get_line_offset(&at) + 1);
    return found;
}

std::string EditorPane::faults_at(int x, int y, bool keyboard) const {
    auto* tv = GTK_TEXT_VIEW(m->view);
    int bx = 0, by = 0, top = 0;
    GtkTextIter at = m->caret(), a;
    bool whole_line = false;
    if (!keyboard) {
        gtk_text_view_window_to_buffer_coords(tv, GTK_TEXT_WINDOW_WIDGET, x, y, &bx, &by);
        GdkRectangle seen;
        gtk_text_view_get_visible_rect(tv, &seen);
        whole_line = bx < seen.x;   // in the margin
        if (whole_line) gtk_text_view_get_line_at_y(tv, &at, by, &top);
        else if (!gtk_text_view_get_iter_at_position(tv, &at, nullptr, bx, by)) return {};
    }
    const int here = gtk_text_iter_get_offset(&at), line = gtk_text_iter_get_line(&at);
    std::string out;
    int said = 0;
    for (const auto& f : m->faults) {
        const auto [from, to] = m->span(f);
        gtk_text_buffer_get_iter_at_offset(m->text(), &a, from);
        if (from >= to || !(whole_line ? gtk_text_iter_get_line(&a) == line : from <= here && here < to + (keyboard ? 1 : 0))) continue;
        if (++said > 5) return out + "\n\n…";
        out += (out.empty() ? "" : "\n\n") + (f.message.size() > 1500 ? std::string(g_utf8_make_valid(f.message.c_str(), 1500)) + "…" : f.message);
    }
    return out;
}

void EditorPane::show_faults() {
    m->fault_lines = [this] {
        std::vector<std::pair<int, core::Severity>> out;
        for (const auto& f : m->faults) {
            GtkTextIter a, b;
            gtk_text_buffer_get_iter_at_mark(m->text(), &a, f.from);
            gtk_text_buffer_get_iter_at_mark(m->text(), &b, f.to);
            if (gtk_text_iter_compare(&a, &b) < 0) out.emplace_back(gtk_text_iter_get_line(&a), f.severity);
        }
        return out;
    };
    gtk_widget_set_has_tooltip(GTK_WIDGET(m->view), TRUE);
    const auto ask = +[](GtkWidget*, int x, int y, gboolean keyboard, GtkTooltip* tip, gpointer pane) -> gboolean {
        auto& me = *static_cast<EditorPane*>(pane);
        // GTK asks again when the text moves under a mouse that doesn't. Nothing is to
        // pop up over what is being typed.
        if (const std::pair now(x, y); !keyboard && now != me.m->mouse) { me.m->mouse = now; me.m->typing = false; }
        if (!keyboard && me.m->typing) return FALSE;
        std::string what = me.faults_at(x, y, keyboard);
        if (const auto name = keyboard ? "" : me.hover_at(x, y); !name.empty()) what += (what.empty() ? "" : "\n\n") + name;
        if (what.empty()) return FALSE;
        gtk_tooltip_set_text(tip, what.c_str());
        return TRUE;
    };
    g_signal_connect(m->view, "query-tooltip", G_CALLBACK(ask), this);
}

}  // namespace naomi
