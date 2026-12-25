#pragma once
#include "core/Compare.hpp"
#include "core/Completion.hpp"
#include "core/Diff.hpp"
#include "core/EditorConfig.hpp"
#include "core/Languages.hpp"
#include "core/LineEdits.hpp"
#include "core/Palette.hpp"
#include "core/Preview.hpp"
#include "core/Search.hpp"
#include "core/Servers.hpp"
#include "widgets/Widgets.hpp"

#include <gdkmm/rectangle.h>
#include <giomm/menumodel.h>
#include <gtk/gtk.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// EditorPane -- the code: GtkSourceView in a scroller, spoken to in plain
// strings. src/EditorPane.cpp is the ONLY file that includes gtksourceview/
// (there is no gtkmm wrapper for GtkSourceView 5, so it uses the C API).
//
// src/EditorPane_text.cpp has the half that is any text view's, and
// src/EditorPane_faults.cpp the errors underlined in it, and src/EditorPane_names.cpp
// what there is to know of a name in it, and src/EditorPane_offers.cpp what could be
// written next, and src/EditorPane_stops.cpp the breakpoints.
//
// It knows nothing about files on disk. The Shell hands it text and a name to
// colour by, and asks for the text back.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class EditorPane : public widgets::ScrolledWindow {
public:
    explicit EditorPane(std::string_view name);
    ~EditorPane() override;
    static std::string library_version();            // for the About window

    // Replaces everything: undo starts afresh, the caret goes to the top, and
    // the text counts as saved. `plain` leaves colouring off (very long lines).
    // set_language_for comes next: it wants the text there.
    void load(const std::string& text, bool plain);
    std::string text() const;

    // Colour by file name and contents, or as `chosen` by hand: an id, or
    // Languages::kPlain. Also looks again at how the text is indented.
    void set_language_for(const std::string& path, const std::string& chosen);
    static const std::vector<std::pair<std::string, std::string>>& languages();   // name and id, in order
    std::string language() const;           // "C++", "sh", or "Plain text"
    std::string language_id() const;        // GtkSourceView's: "cpp", or "" if it has none
    std::string language_by_name(const std::string& path) const;   // the id it would have, if nobody had chosen
    const std::string& chosen_language() const;                    // "" if nobody has
    core::CommentMarks comment_marks() const;

    // What the project says about indenting (its .editorconfig), and what comes of it.
    // `usual`: the settings', where nobody else says.
    void set_rules(const core::EditorRules& rules, const core::Indent& usual = {});
    core::Indent indent() const;

    // Mix the code's colours once, for every pane there is and every one to
    // come; then each pane wears them. False if they could not be put where
    // GtkSourceView reads them (~/.cache/naomi/styles); a plain look stands in.
    static bool mix(const core::Palette& p);
    void wear();                            // a new pane does this itself

    bool modified() const;
    void set_saved();                       // this text is what's on disk now

    // Marked in the margin: new, changed, and where lines were taken out.
    void set_changes(const std::vector<core::LineChange>& changes);

    // ── what a language server finds wrong ─────────────────────────────────
    void check(bool on);                    // is this text checked? Then there is a strip for the marks, left of the numbers
    void set_faults(const std::vector<core::Fault>& faults);     // about the text as it is now. They move with it from here on
    std::pair<int, int> faults() const;     // how many errors and warnings are still there
    std::optional<core::Fault> step_fault(int by);               // to the next error or warning, round and round; nothing: there is none

    // ── what a language server knows of a name ─────────────────────────────
    int at() const;                         // the caret, in characters from the start
    std::string part(int from, int to) const;                    // of the text, in characters
    void set_hover(int from, int to, const std::string& words);  // the answer to on_hover, "" if there is nothing to say
    bool explain(const std::string& words);                      // at the caret, until a key or a click; with the errors there. false: nothing to say
    void set_menu(const Glib::RefPtr<Gio::MenuModel>& extra);    // below the text's own, on a right click

    // ── what could be written next ─────────────────────────────────────────
    // Is there a server that knows, and what makes it a moment to ask (Server::leads, letters)?
    // `by_itself`: while typing, or else only by complete().
    void offer(const std::vector<std::string>& leads, const std::string& letters, bool able, bool by_itself);
    bool complete();                        // at the caret, now. false: there can't be a name here
    void set_offers(int from, const std::vector<core::Offer>& offers, bool ok);   // the answer to on_offer, however late

    struct Source;                          // the GtkSourceView side: src/EditorPane_source.hpp

    // ── debugging ──────────────────────────────────────────────────────────
    struct StopMark { int id = 0, line = 1; bool known = true; };   // known: not that there is no code there
    void stoppable(bool on);                // can a program stop in this text? Then there is a strip to click in
    void set_stops(const std::vector<StopMark>& stops);          // the breakpoints. They move with the text from here on
    std::vector<std::pair<int, int>> stops() const;              // id and line, as of now
    void stand_at(int line, bool here = true);                   // the program does, or waits there for what it called; 0: nowhere
    void show_line(int line);               // the caret to its first word; scrolls only if it is out of sight

    // Turns the pane into one side of a comparison, for good: read-only, each line
    // with its own file's number, the gaps shaded. set_language_for comes next.
    void show_side(const core::CompareSide& side, bool newer, bool plain);

    void wrap(bool on);                     // long lines go on below, at the edge. Not where plain(): GTK is too slow at it
    bool plain() const;                     // shown without colours

    void undo();
    void redo();
    bool can_undo() const;
    bool can_redo() const;

    // 1-based, clamped to the text. Puts the line where it can be seen.
    void go_to(int line, int column);
    int  line() const;
    int  lines() const;                     // how many there are
    int  column() const;                    // in characters, a tab is one
    void focus_text();

    // What is at the top of the view, and putting that there (the preview does both).
    core::ScrollPlace place() const;
    void scroll_to(const core::ScrollPlace& p);

    // ── finding (core/Search has the rules) ─────────────────────────────────
    // Marks every match of a Finder's pattern; "" stops. Not `shown`: only for step().
    void mark(const std::string& pattern, bool cases, bool shown = true);
    void seek();                            // selects the first match from the selection's start on
    enum class Step { None, Went, Round };  // Round: past the end, and from the top again
    Step step(int by);
    std::pair<int, int> found() const;      // which match is selected (0: none), and how many (-1: still counting)
    std::string name_here() const;          // the word at the caret; or ""
    std::string selected_line() const;      // what is selected, if it is on one line; else ""
    std::pair<std::size_t, std::size_t> selection() const;       // in bytes of text()
    void select(int line, int column, int length);               // in characters
    core::Caret caret() const;                                   // the same, and which end the caret is at
    void edit(const core::LineEdit& e);                          // one undo step, and the caret where it says
    void apply(const std::vector<core::Edit>& edits);            // to text(), as one undo step
    void reshape(const std::vector<core::Edit>& edits);          // the same, and the caret stays by its text, where it is on the screen

    void resize(const std::function<void()>& change);            // the letters change size; the place on the screen doesn't

    std::function<void()> on_modified;      // the saved / unsaved state flipped
    std::function<void()> on_caret;         // the caret moved
    std::function<void()> on_text;          // the text changed
    std::function<void()> on_scroll;        // place() changed, and not by scroll_to()
    std::function<void()> on_undo_state;    // can_undo / can_redo changed
    std::function<void()> on_found;         // found() has news
    std::function<void(int by)> on_zoom;    // Ctrl and the wheel
    std::function<void(int at)> on_hover;   // the mouse rests on a name; set_hover answers. Only if check() is on
    std::function<bool(int at, int from)> on_offer;   // what fits the word from there to there? set_offers answers; false: it won't
    std::function<void()> on_no_offers;     // complete() found nothing
    std::function<void(const std::string& line)> on_added;       // with one that was taken: its #include or import
    std::function<void(int line)> on_stop;  // a click in the strip
    std::function<void()> on_follow;        // Ctrl and a click on one: the caret is there now. The same

private:
    struct Still { bool caret = true; double down = 0; int top = 0; };
    Still still() const;
    void hold(const Still& s);
    void settle_indent();
    void settle_wrap();
    void rewrap();
    void tag_side();                        // show_side's colours: where,
    void colour_side();                     // and which
    void copy_without_gaps();
    void show_faults();                     // sets up the dots, and the words where the mouse rests
    void watch_names();                     // sets up the hovering, Ctrl and a click, the right click
    std::string hover_at(int x, int y);
    void watch_offers();                    // sets up what is below
    void unwatch_offers();
    void look_at_offers();                  // something was typed, or the caret moved
    void begin_offers(const GtkTextIter& start, bool asked);
    void ask_offers();
    void show_offers(const core::Offer* marked = nullptr);       // those that fit; `marked` stays so
    void take_offer(int which);             // writes it
    void end_offers();
    bool offer_key(guint key, bool plain, bool shift);           // true: it was for the list
    std::optional<Gdk::Rectangle> word_on_screen() const;
    std::string faults_at(int x, int y, bool keyboard) const;
    void colour_faults();
    void recolour();                        // from scratch
    void scroll_to_caret(double down = 0.35);   // 0: the top of the view, 1: the bottom
    void scroll_to_goal();
    void show_caret();                      // scrolls only if it is out of sight
    void settle();                          // keeps the line scrolled to in place while GTK measures the file

    std::unique_ptr<Source> m;
};

}  // namespace naomi
