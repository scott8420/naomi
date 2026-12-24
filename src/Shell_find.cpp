#include "Shell.hpp"

#include <algorithm>

// Shell_find.cpp -- FINDING. The bar under the text works on the tab in front;
// the panel below works on the folder. What a match is, and what a replace
// makes of it, is core/Search; writing files is core/Contents.

namespace naomi {

namespace {
std::string counted(std::size_t n, const std::string& what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }
}  // namespace

// ── In the file ────────────────────────────────────────────────────────────

void Shell::on_find(bool replace) {  // find
    if (!m_tab) return;
    end_comparison(m_tab);   // it is the text that is searched
    m_go.set_visible(false);
    if (m_rename.get_visible()) close_rename();
    m_find.open(replace, m_tab->pane.selected_line());
}

void Shell::close_find() {  // find
    m_find.shut();
    if (m_tab) m_tab->pane.mark("", false);
    focus_text();
}

void Shell::mark_tab(bool seek) {  // find: what the bar looks for, in the tab in front
    if (!m_find.get_visible() || !m_tab) return;
    std::string why;
    m_finder = core::Finder::make(m_find.query(), why);
    m_tab->pane.mark(m_finder ? m_finder->pattern() : "", m_find.query().cases);
    if (seek && m_finder) m_tab->pane.seek();
    if (!why.empty()) m_find.show_trouble(why);
    else count_found();
}

void Shell::count_found() {  // find: "3 of 12"
    if (!m_find.get_visible() || !m_tab || (!m_finder && !m_find.query().what.empty())) return;
    const auto [at, count] = m_tab->pane.found();
    m_find.show_count(at, count);
}

void Shell::on_find_step(int by) {  // find: F3 works with the bar shut, too
    if (!m_tab) return;
    if (!m_finder) { on_find(false); return; }
    end_comparison(m_tab);
    const bool shown = m_find.get_visible();
    if (!shown) m_tab->pane.mark(m_finder->pattern(), m_finder->query().cases, false);
    const auto went = m_tab->pane.step(by);
    if (!shown) m_tab->pane.mark("", false);
    if (went == EditorPane::Step::None) say("“" + m_finder->query().what + "” is not in this file");
    if (went == EditorPane::Step::Round) say(by > 0 ? "Past the end: from the top again" : "Past the top: from the end again");
    count_found();
}

void Shell::on_replace(bool all) {  // find: this one and on to the next, or every one
    if (!m_tab || !m_finder) return;
    std::vector<core::Edit> edits;
    std::string why = m_finder->replacement_trouble(m_find.with());
    auto& pane = m_tab->pane;
    const std::string text = pane.text();
    if (why.empty() && all) m_finder->plan(text, m_find.with(), edits, why);
    if (why.empty() && !all) {
        // Only a match that is selected: the first press may be the one that finds it.
        const auto [begin, end] = pane.selection();
        std::vector<core::Match> matches;
        m_finder->find(text, matches, why);
        const auto it = std::find_if(matches.begin(), matches.end(), [&, b = begin, e = end](const auto& m) { return m.begin == b && m.end == e; });
        if (it != matches.end()) {
            const std::string was = text.substr(it->begin, it->end - it->begin);
            edits.push_back({it->begin, was, m_finder->replacement(was, it->groups, m_find.with())});
        }
    }
    if (!why.empty()) { m_find.show_trouble(why); return; }
    pane.apply(edits);
    if (all) say(edits.empty() ? "Nothing to replace" : "Replaced " + std::to_string(edits.size()) + ". Ctrl+Z in the text puts them back");
    else on_find_step(1);
    count_found();
}

// ── In the folder ──────────────────────────────────────────────────────────

void Shell::on_search(bool replace) {  // find
    if (m_tree.root().empty()) { say("Open a folder to search in it (Ctrl+Shift+O)"); return; }
    show_below(&m_search);
    m_search.open(replace, m_tab ? m_tab->pane.selected_line() : "");
}

void Shell::close_search() {  // find: the results are kept for next time
    show_below(nullptr);
    focus_text();
}

SearchPane::Place Shell::search_place() const {  // find: a tab's unsaved text is what you mean, not the disk's
    SearchPane::Place p{m_tree.root(), show_all(), {}};
    for (const auto& t : unsaved()) if (!t->doc.path.empty()) p.unsaved[t->doc.path] = t->pane.text();
    return p;
}

void Shell::on_search_go(const std::string& path, int line, int column, int length) {  // find
    open_target({core::tidy_path(path), line, column});
    if (m_tab && m_tab->doc.path == core::tidy_path(path)) m_tab->pane.select(line, column, length);
}

void Shell::on_replace_in_folder(const std::string& what, const std::string& with, const std::vector<core::FileHits>& files,
                                 const core::Finder& finder) {  // find: one step
    std::vector<core::choices::FileEdits> all;
    for (const auto& f : files) all.push_back({f.path, f.text, core::plan_file(f, finder, with)});
    std::erase_if(all, [](const auto& f) { return f.edits.empty(); });
    if (all.empty()) { say("Nothing to replace: they would stay as they are"); return; }
    const std::size_t wanted = all.size();
    const bool kept = core::choices::replace(m_choices, m_desk, what, with, std::move(all));
    const auto left = static_cast<std::size_t>(m_contents.left_unsaved());
    const auto why = m_contents.trouble();
    std::string done = kept ? "Replaced. Menu > Edit > Undo Replace puts everything back" : "Nothing was replaced";
    if (left > 0) done += "   ·   " + counted(left, "file") + (left == 1 ? " has" : " have") + " unsaved text: save " + (left == 1 ? "it" : "them") + " yourself";
    m_search.replaced(done);
    paint_tabs();
    if (!why.empty())
        show_error(kept ? "Some of the " + counted(wanted, "file") + " were left alone" : "Nothing was replaced", why);
}

// What core/Contents asks for: is this file open, and what does its tab say?
std::optional<core::OpenText> Shell::open_text(const std::string& path) {  // find
    const auto tab = tab_of(path);
    if (!tab || tab->asleep) return std::nullopt;   // asleep: it reads the disk when it wakes
    return core::OpenText{tab->pane.text(), tab->doc.dirty, tab->format, tab->stamp,
                          [this, tab](const std::vector<core::Edit>& edits, const std::optional<core::Stamp>& saved) {
                              tab->pane.apply(edits);
                              if (!saved) return;
                              tab->stamp = *saved;
                              tab->gone = false;
                              mark_saved(tab);
                          }};
}

}  // namespace naomi
