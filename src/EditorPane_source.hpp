#pragma once
#include "EditorPane.hpp"
#include "core/Completion.hpp"
#include "core/EditorConfig.hpp"
#include "core/Servers.hpp"

#include <gtk/gtk.h>
#include <sigc++/connection.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// What EditorPane keeps to itself, for its .cpp files and nobody else.
// The names are gtksourceview's; its headers stay in EditorPane.cpp.
typedef struct _GtkSourceBuffer        GtkSourceBuffer;
typedef struct _GtkSourceView          GtkSourceView;
typedef struct _GtkSourceSearchContext GtkSourceSearchContext;

namespace naomi {

class OfferBox;

struct EditorPane::Source {
    GtkSourceBuffer* buffer = nullptr;
    GtkSourceView*   view = nullptr;
    bool             plain = false;
    GtkTextTag*      no_hyphens = nullptr;   // on all of the text
    bool             wrap = false;      // wanted; not done while plain
    GtkWrapMode      wrapping() const;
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
    struct Stop { int id = 0; bool known = true; GtkTextMark* at = nullptr; };
    std::vector<Stop> stops;            // the breakpoints
    GtkWidget*       stop_strip = nullptr;  // left of everything; the view's
    GtkTextMark*     stand = nullptr;   // where the program being debugged is
    bool             stand_here = true; // or only waits there
    std::map<int, bool> stop_lines;     // as of this drawing: from 0, and known
    int              stand_line = -1;
    void look_at_stops();
    struct Name { int from = 0, to = 0; std::string words; };
    std::optional<Name> hover;          // what is known of the name last asked about, until the text changes
    int              asked = -1;        // where a name starts that has been asked about, or is about to be
    sigc::connection rest;              // the mouse is on it, and may move on
    std::function<void()> forget;       // all of that
    std::pair<int, int> mouse{-1, -1};  // where it was last seen
    bool             typing = false;    // since then the text has changed: it is only lying there
    GtkWidget*       bubble = nullptr;  // explain()'s popover, made when first needed; its words
    GtkWidget*       said = nullptr;
    // The name round a place, in characters; nothing if there is none.
    std::optional<std::pair<int, int>> name_at(GtkTextIter at) const;
    bool at_point(int x, int y, GtkTextIter& it) const;   // of the view; false: beside the text, or in the margin
    // What could be written next: the list, from the first letter to the end of the word.
    struct Offering {
        Offering();
        ~Offering();
        std::vector<std::string> leads;
        std::string letters;
        bool able = false, by_itself = true;    // there is a server; without being asked, too
        bool open = false;              // there is a word, from `start` to the caret, that names are looked for to
        bool asked = false;             // by Ctrl+Space
        bool refused = false;           // Esc, at the word that is still at `start`
        bool waiting = false, again = false;    // for an answer; and what it is about has changed since
        GtkTextMark* start = nullptr;
        std::vector<core::Offer> all;
        std::vector<int> shown;         // which of them fit
        int  marked = -1;               // which of those; none: Enter is a new line
        bool typed = false, changed = false;    // one letter; anything. Since last looked at
        bool busy = false;              // it is us, or an undo, that is changing the text
        gint64 since = 0;               // when the list came up
        std::vector<GtkTextMark*> closers;      // a ")" that came with a name, not typed
        std::function<void()> look;     // in a moment
        sigc::connection soon, ask, scrolled;
        GtkEventController* keys = nullptr;
        GtkEventController* focus = nullptr;
        std::unique_ptr<OfferBox> box;  // made when first needed
    } offers;
    bool in_words(const GtkTextIter& line, const GtkTextIter& at) const;   // a comment or a string, but not an #include's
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
    int              spaces = 0;        // or with so many of these
    core::Indent     usual;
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
