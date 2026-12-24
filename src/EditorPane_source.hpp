#pragma once
#include "EditorPane.hpp"
#include "core/EditorConfig.hpp"

#include <gtk/gtk.h>
#include <sigc++/connection.h>

#include <functional>
#include <string>
#include <vector>

// What EditorPane keeps to itself, for its two .cpp files and nobody else.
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
