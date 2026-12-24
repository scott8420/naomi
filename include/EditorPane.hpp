#pragma once
#include "core/Palette.hpp"
#include "core/Preview.hpp"
#include "core/Search.hpp"
#include "widgets/Widgets.hpp"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// EditorPane -- the code: GtkSourceView in a scroller, spoken to in plain
// strings. src/EditorPane.cpp is the ONLY file that includes gtksourceview/
// (there is no gtkmm wrapper for GtkSourceView 5, so it uses the C API).
//
// It knows nothing about files on disk. The Shell hands it text and a name to
// colour by, and asks for the text back.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class EditorPane : public widgets::ScrolledWindow {
public:
    explicit EditorPane(std::string_view name);
    ~EditorPane() override;

    // Replaces everything: undo starts afresh, the caret goes to the top, and
    // the text counts as saved. `plain` leaves colouring off (very long lines).
    void load(const std::string& text, const std::string& path, bool plain);
    std::string text() const;

    // Colour by file name and contents.
    void set_language_for(const std::string& path);
    std::string language() const;           // "C++", "sh", or "Plain text"
    std::string language_id() const;        // GtkSourceView's: "cpp", or "" if it has none
    std::string language_id(const std::string& path) const;   // what it would be under that name

    // Mix the code's colours once, for every pane there is and every one to
    // come; then each pane wears them. False if they could not be put where
    // GtkSourceView reads them (~/.cache/naomi/styles); a plain look stands in.
    static bool mix(const core::Palette& p);
    void wear();                            // a new pane does this itself

    bool modified() const;
    void set_saved();                       // this text is what's on disk now

    bool plain() const;                     // shown without colours

    void undo();
    void redo();
    bool can_undo() const;
    bool can_redo() const;

    // 1-based, clamped to the text. Puts the line where it can be seen.
    void go_to(int line, int column);
    int  line() const;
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
    std::string selected_line() const;      // what is selected, if it is on one line; else ""
    std::pair<std::size_t, std::size_t> selection() const;       // in bytes of text()
    void select(int line, int column, int length);               // in characters
    void apply(const std::vector<core::Edit>& edits);            // to text(), as one undo step
    void reshape(const std::vector<core::Edit>& edits);          // the same, and the caret stays by its text, where it is on the screen

    std::function<void()> on_modified;      // the saved / unsaved state flipped
    std::function<void()> on_caret;         // the caret moved
    std::function<void()> on_text;          // the text changed
    std::function<void()> on_scroll;        // place() changed, and not by scroll_to()
    std::function<void()> on_undo_state;    // can_undo / can_redo changed
    std::function<void()> on_found;         // found() has news

private:
    void scroll_to_caret(double down = 0.35);   // 0: the top of the view, 1: the bottom
    void scroll_to_goal();
    void show_caret();                      // scrolls only if it is out of sight
    void settle();                          // keeps the line scrolled to in place while GTK measures the file

    struct Source;                          // the GtkSourceView side
    std::unique_ptr<Source> m;
};

}  // namespace naomi
