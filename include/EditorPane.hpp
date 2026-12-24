#pragma once
#include "core/Palette.hpp"
#include "widgets/Widgets.hpp"

#include <functional>
#include <memory>
#include <string>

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

    // Mix the code's colours once, for every pane there is and every one to
    // come; then each pane wears them. False if they could not be put where
    // GtkSourceView reads them (~/.cache/naomi/styles); a plain look stands in.
    static bool mix(const core::Palette& p);
    void wear();                            // a new pane does this itself

    bool modified() const;
    void set_saved();                       // this text is what's on disk now

    void undo();
    void redo();
    bool can_undo() const;
    bool can_redo() const;

    // 1-based, clamped to the text. Puts the line where it can be seen.
    void go_to(int line, int column);
    int  line() const;
    int  column() const;                    // in characters, a tab is one
    void focus_text();

    std::function<void()> on_modified;      // the saved / unsaved state flipped
    std::function<void()> on_caret;         // the caret moved
    std::function<void()> on_undo_state;    // can_undo / can_redo changed

private:
    void scroll_to_caret();
    void settle();                          // keeps go_to's line in place while GTK measures the file

    struct Source;                          // the GtkSourceView side
    std::unique_ptr<Source> m;
};

}  // namespace naomi
