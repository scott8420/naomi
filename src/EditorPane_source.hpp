#pragma once
#include "EditorPane.hpp"
#include "core/EditorConfig.hpp"
#include "core/Servers.hpp"

#include <gtk/gtk.h>
#include <sigc++/connection.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

// What EditorPane keeps to itself, for its .cpp files and nobody else.
// The names are gtksourceview's; its headers stay in EditorPane.cpp.
typedef struct _GtkSourceBuffer        GtkSourceBuffer;
typedef struct _GtkSourceView          GtkSourceView;
typedef struct _GtkSourceSearchContext GtkSourceSearchContext;

namespace naomi {

struct EditorPane::Source {
    GtkSourceBuffer* buffer = nullptr;
    GtkSourceView*   view = nullptr;
    bool             plain = false;
    GtkWidget*       margin = nullptr;  // the marks beside the lines; the view's
    std::vector<core::LineChange> changes;
    GtkWidget*       numbers = nullptr; // a comparison's; the view's too
    core::CompareSide side;             // see show_side; no rows otherwise
    bool             newer = false;     // the new one's
    struct Mark {                       // a Fault, held by its text
        GtkTextMark* from = nullptr;
        GtkTextMark* to = nullptr;
        core::Severity severity = core::Severity::Error;
        std::string  message, code;
    };
    std::vector<Mark> faults;           // in the text's order
    GtkWidget*       strip = nullptr;   // the dots left of the numbers; the view's
    GtkTextTag*      fault_tags[3] = {};    // by Severity; made when first needed
    std::function<std::vector<std::pair<int, core::Severity>>()> fault_lines;
    std::pair<int, int> span(const Mark& f) const;   // where it is now, in characters
    std::vector<gulong> signals;
    GtkSourceSearchContext* search = nullptr;   // made when first asked for
    bool             seeking = false;   // a scroll is still settling (see settle)
    GtkTextMark*     goal = nullptr;    // what it is to: the caret, or `top`
    GtkTextMark*     top = nullptr;
    double           down = 0.35;
    double           driven = -1;       // where scroll_to() left the view: not news
    sigc::connection settle_soon, undone, sized, scrolled;
    std::function<void()> after_undo;

    std::string chosen;                 // the language given by hand
    core::EditorRules rules;
    bool             has_tabs = false;  // the text came indented with them
    core::Indent     indent;
    double           turned = 0;        // Ctrl and the wheel, not yet a whole step

    static GdkRGBA mark_colour();       // of what differs in a line, from the palette
    static GdkRGBA fault_colour(core::Severity s);

    GtkTextBuffer* text() const { return GTK_TEXT_BUFFER(buffer); }
    GtkTextIter caret() const {
        GtkTextIter it;
        gtk_text_buffer_get_iter_at_mark(text(), &it, gtk_text_buffer_get_insert(text()));
        return it;
    }
    // Between bytes of text() (`all`) and places in the buffer.
    std::size_t byte_of(const GtkTextIter& to) const;
    GtkTextIter at_byte(const std::string& all, std::size_t byte) const;
};

}  // namespace naomi
