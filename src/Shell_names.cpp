#include "Shell.hpp"
#include "Log.hpp"

#include <algorithm>
#include <filesystem>
#include <utility>

// Shell_names.cpp -- NAMES IN THE CODE. What this is, where it is defined and used, and
// giving it another name; and the way back from there. Knowing it is a language
// server's work (core/Lsp, kept by LanguageHelp); the files are written by
// core/Contents, as one undo step.

namespace fs = std::filesystem;

namespace naomi {

namespace {
using Wish = core::Lsp::Wish;
constexpr std::size_t kMostRest = 2000;      // places where the old name still is: past that, nobody goes through them

std::string counted(std::size_t n, const std::string& what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }
std::size_t places(const std::vector<core::FileHits>& files) {
    std::size_t n = 0;
    for (const auto& f : files) n += f.hits.size();
    return n;
}
std::string in_files(const std::vector<core::FileHits>& files) { return counted(places(files), "place") + " in " + counted(files.size(), "file"); }
std::string quoted(const std::string& s) { return "“" + s + "”"; }
}  // namespace

bool Shell::knows_names() {  // names
    using State = LanguageHelp::State;
    if (!m_tab || !in_the_text()) return false;
    const auto* r = m_help.of(m_tab->doc.path);
    if (!checks_typing()) say("This comes with marking errors, which is switched off: Menu > Build > Mark Errors While Typing");
    else if (!r) say("Naomi knows nothing about names in " + m_tab->pane.language() + (m_tab->doc.path.empty() ? " that isn't saved yet" : ""));
    else if (r->state == State::Missing || r->state == State::Stopped || r->state == State::TooMuch) on_help_asked();   // it says what is the matter
    else return true;
    return false;
}

void Shell::on_answer(const core::Lsp::Answer& a) {  // names
    const auto tab = tab_of(a.path);
    if (a.wish == Wish::Uses) { on_used(a); return; }   // they are in the panel, whatever tab is in front
    if (a.wish == Wish::Offers) { if (tab) tab->pane.set_offers(a.from, a.offers, a.ok); return; }
    if (!tab || tab != m_tab) return;   // nobody is waiting there any more
    switch (a.wish) {
        case Wish::Hover:
            if (!std::exchange(m_explaining, false)) {
                if (a.ok) tab->pane.set_hover(a.from, a.to, a.words);
            } else if (!tab->pane.explain(a.ok ? a.words : "")) say(a.ok ? "Nothing is known about this" : a.words);
            return;
        case Wish::Definition: on_defined(a); return;
        case Wish::Uses: case Wish::Offers: return;
        case Wish::Name:
            if (m_renaming.path != a.path) return;
            if (!a.ok) { m_renaming = {}; say("This can't be renamed: " + a.words); return; }
            m_renaming.was = tab->pane.part(a.from, a.to);
            m_renaming.at = a.from;
            if (m_find.get_visible()) close_find();   // one bar at a time
            m_go.set_visible(false);
            m_rename.open(m_renaming.was);
            return;
        case Wish::Rename: on_renamed(a); return;
    }
}

// A server goes by the whole name of a file, links followed; a tab may have it by another.
void Shell::own_names(std::vector<core::FileHits>& files) const {  // names
    for (auto& f : files) {
        auto tab = tab_of(f.path);
        for (const auto& t : m_tabs) {
            std::error_code ec;
            if (!tab && !t->doc.path.empty() && fs::equivalent(t->doc.path, f.path, ec) && !ec) tab = t;
        }
        if (!tab) continue;
        f.path = tab->doc.path;
        f.unsaved = tab->doc.dirty;
    }
}

// ── What is it, and where ──────────────────────────────────────────────────

void Shell::on_hover_wanted(const Tab& tab, int at) {  // names
    if (&tab != m_tab.get() || !m_help.ask({Wish::Hover, tab.doc.path, at, {}, {}})) return;
    m_explaining = false;
}

void Shell::on_explain() {  // names: Ctrl+F1
    if (!knows_names()) return;
    m_explaining = m_help.ask({Wish::Hover, m_tab->doc.path, m_tab->pane.at(), {}, {}});
}

// ── What could be written next ─────────────────────────────────────────────

bool Shell::on_offers_wanted(const Tab& tab, int at, int from) {  // names
    // Before it has read what the file includes, a server may offer any word at all.
    const auto* r = &tab == m_tab.get() ? m_help.of(tab.doc.path) : nullptr;
    if (!r || (r->state != LanguageHelp::State::Checked && r->state != LanguageHelp::State::Unknown && r->state != LanguageHelp::State::Unable)) return false;
    return m_help.ask({Wish::Offers, tab.doc.path, at, {}, {}, from});
}

void Shell::on_complete() {  // names: Ctrl+Space
    if (!knows_names()) return;
    const auto* r = m_help.of(m_tab->doc.path);
    if (r && r->state == LanguageHelp::State::Checking) say(r->server->program + " is still reading this file");
    else if (!m_tab->pane.complete()) say("Nothing to suggest here");
}

void Shell::on_definition() {  // names: F12
    if (knows_names()) m_help.ask({Wish::Definition, m_tab->doc.path, m_tab->pane.at(), {}, {}});
}

void Shell::on_defined(const core::Lsp::Answer& a) {  // names
    if (!a.ok) { say(a.words); return; }
    auto files = a.files;
    own_names(files);
    if (files.empty()) {
        say(a.unread > 0 ? "It is defined in a file that can't be read" : "No definition of this is known");
        return;
    }
    const auto& f = files.front();
    const auto& h = f.hits.front();
    if (places(files) == 1) {
        if (f.path == a.path && h.line == m_tab->pane.line() && m_tab->pane.column() >= h.column && m_tab->pane.column() <= h.column + h.length) {
            say("This is where it is defined");
            return;
        }
        leave();
        open_target({core::tidy_path(f.path), h.line, h.column});
        return;
    }
    show_below(&m_search);
    m_search.show(h.was, files, "It is defined in " + in_files(files));
}

void Shell::on_uses() {  // names: Shift+F12
    if (!knows_names()) return;
    const std::string path = m_tab->doc.path;
    const int at = m_tab->pane.at();
    m_uses = {path, true, false};
    m_help.whole({path, [this, path, at] {
        m_uses.waiting = false;
        if (!m_help.ask({Wish::Uses, path, at, {}, {}})) say("The program that knows this isn't running");
    }, [this, path, at](int percent) {
        // What is known by now, and the rest when it has been read.
        if (!m_uses.some) m_uses.some = m_help.ask({Wish::Uses, path, at, {}, {}});
        const std::string so_far = "The project is still being read (" + std::to_string(percent) + "%), so there may be more";
        if (m_search.get_visible() && m_search.showing()) m_search.say(so_far); else say(so_far);
    }});
}

void Shell::on_used(const core::Lsp::Answer& a) {  // names
    const bool all = !m_uses.waiting;
    if (!a.ok) { if (all) say(a.words); return; }
    auto files = a.files;
    own_names(files);
    if (files.empty()) { if (all) say("No uses of this are known"); return; }
    // Through a macro it has the macro's name, so the most common one is the name.
    std::map<std::string, int> names;
    for (const auto& f : files) for (const auto& h : f.hits) ++names[h.was];
    const auto name = std::max_element(names.begin(), names.end(), [](const auto& x, const auto& y) { return x.second < y.second; })->first;
    std::string note = quoted(name) + ": " + in_files(files);
    if (a.unread > 0) note += "   ·   " + counted(static_cast<std::size_t>(a.unread), "place") + " in files that can't be read";
    const auto* r = m_help.of(a.path);
    if (!all) note += "   ·   The project is still being read, so there may be more";
    else if (r && r->server->flags && core::index_folder(r->flags).empty()) note += "   ·   Only in the open files and what they include: there is no compile_commands.json";
    show_below(&m_search);
    m_search.show(name, files, note);
}

void Shell::stop_uses() {  // names
    if (!m_uses.waiting) return;
    m_uses.waiting = false;
    m_help.whole({});
    if (m_search.showing()) m_search.say("Not all of the project had been read, so there may be more: Shift+F12 looks again");
}

// ── Another name for it ────────────────────────────────────────────────────

void Shell::on_rename_name() {  // names: F2
    if (!knows_names()) return;
    m_renaming = {m_tab->doc.path, {}, {}, m_tab->pane.at()};
    if (!m_help.ask({Wish::Name, m_renaming.path, m_renaming.at, {}, {}})) m_renaming = {};
}

void Shell::close_rename() {  // names
    m_rename.set_visible(false);
    if (!m_renaming.now.empty()) m_help.whole({});   // no waiting for it
    m_renaming = {};
    focus_text();
}

void Shell::names_changed() {  // names: what was asked is about another text now
    if (m_rename.get_visible()) { close_rename(); say("The text has changed: F2 starts again"); }
    m_renaming = {};
    if (m_tab && m_uses.path == m_tab->doc.path) stop_uses();   // the place it was about has moved
}

void Shell::on_rename_to(const std::string& now) {  // names
    if (m_renaming.path.empty()) { close_rename(); return; }
    // The servers know the last few tabs looked at. Another one's unsaved text they
    // would take from the disk, and miss what is new in it.
    const auto* mine = m_help.of(m_renaming.path);
    for (const auto& t : unsaved()) {
        const auto* server = core::server_for(t->pane.language_id());
        if (t->doc.path.empty() || !mine || server != mine->server || m_help.of(t->doc.path)) continue;
        m_rename.trouble("Save " + quoted(core::doc_display_name(t->doc)) + " first: the name may be in it");
        return;
    }
    stop_uses();
    m_renaming.now = now;
    m_rename.busy("Looking for it…");
    m_help.whole({m_renaming.path, [this] {
        if (!m_help.ask({Wish::Rename, m_renaming.path, m_renaming.at, m_renaming.was, m_renaming.now})) m_rename.trouble("The program that knows this isn't running");
    }, [this](int percent) {
        m_rename.busy("Reading the project first: " + std::to_string(percent) + "%");
    }});
}

void Shell::on_renamed(const core::Lsp::Answer& a) {  // names
    if (m_renaming.path != a.path || m_renaming.now.empty()) return;
    if (!a.ok) { m_rename.trouble(a.words); return; }
    auto files = a.files;
    own_names(files);
    const auto was = m_renaming.was, now = m_renaming.now;
    std::vector<core::choices::FileEdits> all;
    for (const auto& f : files) {
        all.push_back({f.path, f.text, {}});
        for (const auto& h : f.hits) all.back().edits.push_back({h.at, h.was, now});
    }
    close_rename();   // before the text changes under it
    const auto* r = m_help.of(a.path);
    const Renamed done{a.path, was, now, r ? r->flags : "", r ? r->server->files : "", in_files(files)};
    const auto others = std::count_if(files.begin(), files.end(), [&](const auto& f) { return f.path != a.path; });
    if (!r || !r->server->flags || !core::index_folder(done.flags).empty() || others == 0) { write_rename(done, std::move(all)); return; }
    ask("Rename " + quoted(was) + " in " + in_files(files) + "?",
        "There may be more: without a compile_commands.json, only the open files and what they include have been read. CMake writes one if "
        "CMakeLists.txt says set(CMAKE_EXPORT_COMPILE_COMMANDS ON) below project().",
        {"Cancel", "Rename These"}, [this, done, all](int button) { if (button == 1) write_rename(done, all); });
}

void Shell::write_rename(const Renamed& done, std::vector<core::choices::FileEdits> all) {  // names: a file that has changed since stops it
    const auto& [path, was, now, flags, suffixes, where] = done;
    if (m_search.get_visible() && m_search.showing()) close_search();   // those places are not what they were
    if (auto lg = log::get(log::Area::Io)) lg->info("rename '{}' to '{}': {}", was, now, where);
    const bool kept = core::choices::rename_symbol(m_choices, m_desk, was, now, std::move(all));
    const auto left = static_cast<std::size_t>(m_contents.left_unsaved());
    const auto why = m_contents.trouble();
    paint_tabs();
    m_help.look_again();
    if (!kept) {
        show_error("Nothing was renamed", why.empty() ? "The files are as they were." : why);
        return;
    }
    std::string said = "Renamed " + quoted(was) + " to " + quoted(now) + " in " + where;
    if (left > 0) said += ". " + counted(left, "file") + (left == 1 ? " isn't" : " aren't") + " saved yet";
    said += ". Menu > Edit > Undo Rename puts it back";
    say(said);
    const std::string code = core::project_root(flags);
    if (const auto root = !code.empty() ? code : core::is_inside(path, m_tree.root()) ? m_tree.root() : ""; !root.empty())
        look_for_rest(was, root, suffixes, said);
}

// A server renames what it understood. The same word in a macro, a comment, or a file
// that isn't built stays, and that may be a mistake: so it is shown, not done.
void Shell::look_for_rest(const std::string& was, const std::string& root, const std::string& files, const std::string& said) {  // names
    std::string why;
    core::SearchJob job;
    job.root = root;
    job.only = files;
    job.finder = core::Finder::make({was, true, true}, why);
    job.unsaved = search_place().unsaved;
    job.max = kMostRest;
    if (!job.finder || m_rest_work.running()) return;
    m_rest_work.start([job](const auto& stop) {
        std::vector<core::FileHits> out;
        core::search_folder(job, [&](core::FileHits&& f) { out.push_back(std::move(f)); }, {}, stop);
        return out;
    }, [this, was, said](std::vector<core::FileHits> rest) {
        if (rest.empty()) return;
        own_names(rest);
        show_below(&m_search);
        m_search.show(was, rest, quoted(was) + " is still in " + in_files(rest) + ": in a macro or a comment, or it is another thing of that name");
        say(said);
    });
}

// ── The way back ───────────────────────────────────────────────────────────

void Shell::leave() {  // names
    if (m_tab) m_trail.leave({m_tab->doc.path, m_tab->pane.line(), m_tab->pane.column()});
}

void Shell::on_trail(bool forward) {  // names: Alt+Left, Alt+Right
    const core::Trail::Place here{m_tab ? m_tab->doc.path : "", m_tab ? m_tab->pane.line() : 0, m_tab ? m_tab->pane.column() : 0};
    const auto to = forward ? m_trail.forward(here) : m_trail.back(here);
    if (to) open_target({to->path, to->line, to->column});
    else say(forward ? "Nothing to go forward to" : "Nowhere to go back to: this is where you started");
}

}  // namespace naomi
