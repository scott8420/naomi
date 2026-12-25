#include "Shell.hpp"
#include "Log.hpp"
#include "core/Diff.hpp"

#include <glibmm/main.h>

#include <algorithm>
#include <filesystem>
#include <utility>

// Shell_disk.cpp -- THE DISK. Both ways a text and its file can part: something
// else writes to an open file (core/DiskNews has the rule), and text that isn't
// saved yet, kept where a crash can't reach it (core/Unsaved).

namespace fs = std::filesystem;

namespace naomi {

namespace {
std::string quoted(const core::DocState& d) { return "“" + core::doc_display_name(d) + "”"; }
constexpr unsigned kKeepSoon = 2000;   // ms from the first change to a kept copy
}  // namespace

// ── Something else wrote to it ─────────────────────────────────────────────

void Shell::check_disks() {  // disk: the window came to the front, or a question was answered
    if (m_dialogs > 0) { m_check_later = true; return; }
    m_check_later = false;
    const auto tabs = m_tabs;
    for (const auto& t : tabs)
        if (!t->asleep && !t->doc.path.empty() && core::glance(t->doc.path) != t->seen) check_disk(t);
    check_rules();
}

void Shell::check_disk(const TabPtr& tab) {  // disk
    if (tab->asleep || tab->doc.path.empty()) return;
    if (m_dialogs > 0) {   // the question may be about this very text
        tab->seen.device = ~0ull;   // nothing looks like that
        m_check_later = true;
        return;
    }
    tab->seen = core::glance(tab->doc.path);   // before the reading: a write in between is news again
    core::TextFile now;
    std::string why;
    const auto news = core::disk_news(tab->doc.path, tab->stamp, tab->pane.text(), tab->doc.dirty, now, why);

    // Gone, or empty: it may only be on its way (git takes a file away and puts
    // the new one in its place). Look once more before believing it.
    const bool halfway = (news == core::News::Gone && !tab->gone) ||
                         ((news == core::News::Reload || news == core::News::Ask) && now.stamp.size == 0);
    if (halfway && !std::exchange(tab->waited, true)) { tab->watch.again(700); return; }
    tab->waited = false;
    if (auto lg = log::get(log::Area::Io)) lg->info("disk '{}': news {}", tab->doc.path, static_cast<int>(news));

    switch (news) {
        case core::News::Nothing:
            if (now.stamp == tab->stamp && now.stamp.exists) { tab->gone = false; tab->notice.hush(); }   // back as it was
            return;
        case core::News::Agree:
            tab->format = now.format;
            tab->stamp = now.stamp;
            tab->gone = false;
            tab->notice.hush();
            mark_saved(tab);
            if (tab == m_tab) update_status();
            return;
        case core::News::Reload:
            reload(tab, now);
            if (tab == m_tab) say("It changed on disk, so this is the new one. Ctrl+Z has the old");
            return;
        case core::News::Ask:
            tab->gone = false;
            mark_parted(tab);
            if (tab == m_tab) { m_said.clear(); update_status(); }   // "so this is the new one": not any more
            tab->notice.show(quoted(tab->doc) + " changed on disk, and you have unsaved text here.",
                {{"Keep Mine", "Saving will write over what is on the disk", [this, tab, theirs = now.stamp] {
                     tab->stamp = theirs;
                     tab->notice.hush();
                     tab->keep_due = true;
                     keep_soon();
                     if (tab == m_tab) { tab->focus_text(); say("Yours stays. Saving writes over what is on the disk"); }
                 }},
                 {"Load the New One", "Ctrl+Z brings yours back", [this, tab] {
                     core::TextFile file;
                     std::string trouble;
                     if (!core::read_text_file(tab->doc.path, file, trouble)) { show_error("Could not read " + quoted(tab->doc), trouble); return; }
                     reload(tab, file);
                     if (tab == m_tab) { tab->focus_text(); say("Loaded from the disk. Ctrl+Z brings yours back"); }
                 }}});
            return;
        case core::News::Gone:
            if (tab->gone) return;
            tab->gone = true;
            mark_parted(tab);   // the only copy: closing has to ask
            tab->notice.show(quoted(tab->doc) + " is gone from the disk: deleted or moved. Its text is still here.",
                {{"Save It Again", "Puts it back where it was", [this, tab] { save_to(tab, tab->doc.path, [] {}); }},
                 {"Close Tab", "", [this, tab] { on_close_tab(tab); }}});
            return;
        case core::News::NotText:
            mark_parted(tab);
            tab->notice.show(quoted(tab->doc) + " changed on disk into something Naomi can't show. " + why + " This is how it was.",
                {{"Close Tab", "", [this, tab] { on_close_tab(tab); }}});
            return;
    }
}

void Shell::mark_saved(const TabPtr& tab) {  // disk: this text is what the disk has
    info_soon();
    tab->parted = false;
    tab->pane.set_saved();
    tab->pane.on_modified();   // GTK is silent if it thought so already
}

void Shell::mark_parted(const TabPtr& tab) {  // disk: and no undoing leads back to what it has
    tab->parted = true;
    tab->pane.on_modified();
}

// One undo step, and the caret stays by its text.
void Shell::reload(const TabPtr& tab, const core::TextFile& now) {  // disk
    const bool plain = core::longest_line(now.text) > core::kLongLine;
    if (plain && !tab->pane.plain()) {   // too much for the colouring: from scratch
        const int line = tab->pane.line(), column = tab->pane.column();
        tab->pane.load(now.text, true);
        dress(*tab);
        tab->pane.go_to(line, column);
    } else tab->pane.reshape(core::edits_between(tab->pane.text(), now.text));
    tab->format = now.format;
    tab->stamp = now.stamp;
    tab->gone = false;
    tab->notice.hush();
    mark_saved(tab);
    if (tab == m_tab) update_status();
}

// ── Text that isn't saved yet ──────────────────────────────────────────────

void Shell::keep_soon() {  // disk: a while after the first change, not the last, or a fast typist is never safe
    if (m_keep_timer.connected()) return;
    std::size_t most = 0;
    for (const auto& t : m_tabs) if (t->keep_due) most = std::max(most, t->kept_size);
    const auto wait = kKeepSoon + static_cast<unsigned>(std::min<std::size_t>(most >> 10, 30000));   // a second more for each MB
    m_keep_timer = Glib::signal_timeout().connect([this] { keep_now(); return false; }, wait);
}

void Shell::keep_now() {  // disk
    m_keep_timer.disconnect();
    for (const auto& t : m_tabs) {
        if (!std::exchange(t->keep_due, false)) continue;
        if (!t->doc.dirty) { let_go(t); continue; }
        if (t->kept.empty()) {
            std::string why;
            t->kept = m_rooms.new_file(why);
            if (t->kept.empty()) { not_kept(why); return; }
        }
        core::Unsaved u{t->kept, t->doc.path, t->format, t->stamp, t->line(), t->column(), t->pane.text(), 0};
        t->kept_size = u.text.size();
        m_keeper.keep(std::move(u));
    }
}

void Shell::let_go(const TabPtr& tab) {  // disk: saved, or not wanted
    if (!tab->kept.empty()) m_keeper.forget(tab->kept);
    tab->kept.clear();
    tab->keep_due = false;
}

void Shell::not_kept(const std::string& why) {  // disk: "" = it goes well again
    if (why == std::exchange(m_not_kept, why) || why.empty()) return;   // said already
    if (auto lg = log::get(log::Area::Io)) lg->error("unsaved text is not being kept: {}", why);
    say("Unsaved text is not safe from a crash just now, so save often. " + why);
}

void Shell::end_keeping() {  // disk: the window is closing, and everything was asked
    m_keep_timer.disconnect();
    for (const auto& t : m_tabs) let_go(t);
    m_keeper.finish();
    m_rooms.close();
}

// Logging out, Ctrl+C in the terminal: no time for questions, so keep it all.
void Shell::on_told_to_stop() {  // disk
    for (const auto& t : m_tabs) t->keep_due = t->doc.dirty;
    keep_now();
    keep_project();
    save_session();
    m_keeper.finish();
    m_rooms.close();
}

void Shell::offer_unsaved() {  // disk: at the start
    std::vector<std::string> unreadable;
    auto left = m_rooms.left_behind(unreadable);
    if (!unreadable.empty()) say("Some unsaved text from last time could not be read. It is still in " + fs::path(unreadable.front()).parent_path().string());
    std::erase_if(left, [this](const core::Unsaved& u) {
        if (core::worth_offering(u)) return false;
        m_keeper.forget(u.file);
        return true;
    });
    if (left.empty()) return;

    constexpr std::size_t kShown = 8;
    std::string names;
    for (std::size_t i = 0; i < left.size() && i < kShown; ++i) names += core::describe(left[i]) + "\n";
    if (left.size() > kShown) names += "and " + std::to_string(left.size() - kShown) + " more\n";
    ask("Naomi stopped before this was saved. Bring it back?",
        names + "\nIt comes back unsaved: your files stay as they are until you save.",
        {"Not Now", "Throw Away", "Bring Back"}, [this, left](int answer) {
            if (answer == 0) { say("Kept. Naomi asks again next time"); return; }
            for (const auto& u : left) {
                if (answer == 1) m_keeper.forget(u.file);
                else bring_back(u);
            }
            if (answer == 2) say(left.size() == 1 ? "It is back, and not saved yet" : std::to_string(left.size()) + " are back, and not saved yet");
        });
}

void Shell::bring_back(const core::Unsaved& u) {  // disk
    std::string path = u.path;
    auto tab = tab_of(path);
    if (tab && !tab->asleep && tab->doc.dirty) {   // that one has newer words of its own
        tab = nullptr;
        path.clear();
    }
    const bool fresh = !tab;
    if (fresh) tab = std::make_shared<Tab>();
    // The disk's text first and yours on top, so Ctrl+Z shows what was there.
    core::TextFile disk;
    std::string why;
    const bool there = !path.empty() && core::read_text_file(path, disk, why);
    const bool plain = std::max(core::longest_line(disk.text), core::longest_line(u.text)) > core::kLongLine;
    tab->doc.path = path;
    tab->asleep = false;
    tab->pane.load(disk.text, plain);
    dress(*tab);
    tab->format = u.format;
    tab->stamp = path.empty() ? core::Stamp{} : u.stamp;   // what yours was made from: a change since is noticed below
    tab->gone = tab->parted = false;
    if (fresh) add_tab(tab);
    tab->kept = u.file;
    tab->kept_size = u.text.size();
    tab->pane.reshape(core::edits_between(disk.text, u.text));
    if (!there) dress(*tab);   // its first words may say what it is
    tab->pane.go_to(u.line, u.column);
    if (!path.empty()) tab->watch.follow(path);
    show_tab(tab);
    if (!path.empty()) check_disk(tab);
}

}  // namespace naomi
