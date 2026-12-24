#pragma once
#include "core/Palette.hpp"
#include "core/Preview.hpp"
#include "widgets/Widgets.hpp"

#include <chrono>
#include <functional>
#include <memory>
#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// PreviewPane -- the page beside the text: Markdown, HTML, SVG. WebKitGTK shows
// it; src/PreviewPane.cpp is the ONLY file that includes webkit/.
//
// SCRIPTS AND THE NETWORK ARE OFF, by three locks that don't lean on each
// other: the page's own scripts are taken out as it is read; a policy it can't
// lift allows only files and what is inside the text; and the engine's network
// goes to a door nobody answers. `web` opens them, for one file. Wherever a
// page tries to go, it doesn't: a click comes out as on_link, anything else is
// dropped. Nothing it keeps (cookies, storage) reaches the disk.
//
// Typing never waits: the text is asked for a moment later, and not again
// until the page has shown what it was given. WebKit starts with the first
// show() and ends with shut().
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class PreviewPane : public widgets::Box {
public:
    explicit PreviewPane(std::string_view name);
    ~PreviewPane() override;
    static std::string library_version();            // for the About window

    // Another file, or the same one again: asks for its text either way.
    void show(core::PreviewKind kind, const std::string& path, bool web);
    void shut();                                    // hidden, and WebKit gone
    void text_changed();                            // on_text will be asked, in a moment
    void scroll_to(const core::ScrollPlace& p);
    void go_to_heading(const std::string& anchor);  // once the page is there
    void wear(const core::Palette& p);

    std::function<std::string()>                   on_text;     // the text to show
    std::function<void(const core::ScrollPlace&)>  on_scroll;   // the reader scrolled here
    std::function<void(const std::string& uri)>    on_link;     // clicked
    std::function<void(bool web)>                  on_web;      // the button on the bar

private:
    struct Web;                                     // the WebKit side
    void make();                                    // a view fit for m_kind and m_web
    void drop();
    void load(const std::string& body, const char* type);
    void draw();
    void drawn();                                   // the page has what it was given
    void heard(const std::string& message);         // from resources/preview/page.js
    void stuck();                                   // it has not answered for seconds
    void send_place();
    void paint_bar();

    std::unique_ptr<Web> m;
    widgets::Box    m_bar;
    widgets::Label  m_note;
    widgets::Button m_allow;

    core::PreviewKind m_kind = core::PreviewKind::None;
    std::string m_path;
    bool        m_web = false;
    bool        m_wants = false;         // the text asks for what is off
    std::string m_trouble;

    std::string m_names, m_ground, m_checks[2];    // the palette, for the page

    bool m_there = false;                // Markdown: the empty page is up, and takes text
    bool m_busy = false;                 // something was given to it and is not shown yet
    bool m_again = false;                // and there is newer
    std::string       m_anchor;
    core::ScrollPlace m_place;
    std::chrono::milliseconds m_cost{0};   // what the last drawing took on our side
    sigc::connection m_soon, m_watch, m_moving;
};

}  // namespace naomi
