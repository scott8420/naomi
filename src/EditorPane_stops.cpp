#include "EditorPane_source.hpp"

#include <algorithm>

// EditorPane_stops.cpp -- breakpoints, and the line a program being debugged stands
// at. Each is held by a mark, so it moves with its text. The Shell decides what is
// one (core/DebugPlan); this shows them, and says where they are by now.

namespace naomi {

void EditorPane::stoppable(bool on) { gtk_widget_set_visible(m->stop_strip, on); }

void EditorPane::set_stops(const std::vector<StopMark>& stops) {
    if (stops.empty() && m->stops.empty()) return;
    for (const auto& s : m->stops) gtk_text_buffer_delete_mark(m->text(), s.at);
    m->stops.clear();
    GtkTextIter it;
    for (const auto& s : stops) {
        // The start of the line. What is written above it goes above; and so does the
        // mark, if its own text does.
        gtk_text_buffer_get_iter_at_line(m->text(), &it, std::clamp(s.line, 1, lines()) - 1);
        while (!gtk_text_iter_ends_line(&it) && g_unichar_isspace(gtk_text_iter_get_char(&it))) gtk_text_iter_forward_char(&it);
        m->stops.push_back({s.id, s.known, gtk_text_buffer_create_mark(m->text(), nullptr, &it, FALSE)});
    }
    gtk_widget_queue_draw(m->stop_strip);
}

std::vector<std::pair<int, int>> EditorPane::stops() const {
    std::vector<std::pair<int, int>> out;
    GtkTextIter it;
    for (const auto& s : m->stops) {
        gtk_text_buffer_get_iter_at_mark(m->text(), &it, s.at);
        out.emplace_back(s.id, gtk_text_iter_get_line(&it) + 1);
    }
    return out;
}

void EditorPane::stand_at(int line, bool here) {
    if (line <= 0 && !m->stand) return;
    if (m->stand) gtk_text_buffer_delete_mark(m->text(), std::exchange(m->stand, nullptr));
    if (line > 0) {
        GtkTextIter it;
        gtk_text_buffer_get_iter_at_line(m->text(), &it, std::min(line, lines()) - 1);
        m->stand = gtk_text_buffer_create_mark(m->text(), nullptr, &it, TRUE);
        m->stand_here = here;
    }
    gtk_widget_queue_draw(m->stop_strip);
    gtk_widget_queue_draw(GTK_WIDGET(m->view));
}

void EditorPane::Source::look_at_stops() {   // before each drawing
    GtkTextIter it;
    stop_lines.clear();
    for (const auto& s : stops) {
        gtk_text_buffer_get_iter_at_mark(text(), &it, s.at);
        auto& known = stop_lines.try_emplace(gtk_text_iter_get_line(&it), false).first->second;
        known = known || s.known;
    }
    stand_line = -1;
    if (!stand) return;
    gtk_text_buffer_get_iter_at_mark(text(), &it, stand);
    stand_line = gtk_text_iter_get_line(&it);
}

std::string EditorPane::name_here() const {
    const auto in_name = [](gunichar c) { return c == '_' || g_unichar_isalnum(c); };
    GtkTextIter from = m->caret(), to = from;
    while (in_name(gtk_text_iter_get_char(&to))) gtk_text_iter_forward_char(&to);
    for (GtkTextIter before = from; gtk_text_iter_backward_char(&before) && in_name(gtk_text_iter_get_char(&before));) from = before;
    if (g_unichar_isdigit(gtk_text_iter_get_char(&from))) return "";
    char* made = gtk_text_iter_get_text(&from, &to);
    std::string out(made);
    g_free(made);
    return out;
}

void EditorPane::show_line(int line) {
    GtkTextIter it;
    gtk_text_buffer_get_iter_at_line(m->text(), &it, std::clamp(line, 1, lines()) - 1);
    while (!gtk_text_iter_ends_line(&it) && g_unichar_isspace(gtk_text_iter_get_char(&it))) gtk_text_iter_forward_char(&it);
    gtk_text_buffer_place_cursor(m->text(), &it);
    show_caret();
}

}  // namespace naomi
