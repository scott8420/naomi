#include "Shell.hpp"
#include "core/OpenTarget.hpp"

#include <glibmm/main.h>
#include <gio/gio.h>

#include <algorithm>
#include <filesystem>
#include <utility>

// Shell_info.cpp -- INFO. The panel about the selected file: which one that is,
// and when to look at it again. What there is to say is core/FileInfo and core/Git.
//
// The selected file is the one you touched last: a row of the tree, once you go
// there, or the tab in front, once you are back in the text.

namespace fs = std::filesystem;

namespace naomi {

namespace {
std::string words_for(core::GitMark mark) {
    switch (mark) {
        case core::GitMark::Changed:  return "Changed since the last commit";
        case core::GitMark::New:      return "New: not in the last commit";
        case core::GitMark::Conflict: return "In conflict: both sides changed it";
        case core::GitMark::Gone:     return "Deleted since the last commit";
        case core::GitMark::Inside:   return "Something in it changed since the last commit";
        case core::GitMark::None:     break;
    }
    return "As it was in the last commit";
}

// The desktop's word for it. Safe on a thread.
std::pair<std::string, std::string> type_of(const std::string& name, const std::string& head) {
    gchar* type = g_content_type_guess(name.c_str(), reinterpret_cast<const guchar*>(head.data()), std::min<gsize>(head.size(), 4096), nullptr);
    gchar* words = g_content_type_get_description(type);
    gchar* mime = g_content_type_get_mime_type(type);
    std::pair<std::string, std::string> out(words ? words : "", mime ? mime : "");
    g_free(type);
    g_free(words);
    g_free(mime);
    return out;
}
}  // namespace

void Shell::show_info(bool shown) {  // info
    const bool had = get_focus() && get_focus()->is_ancestor(m_info);
    m_act_info->change_state(shown);
    m_info.pull(shown);
    if (shown) look_info();
    else if (had) focus_text();
    session_changed();
}

void Shell::on_selected(const std::string& path) {  // info: "" is the tab in front
    if (path == m_info_of) return;
    m_info_of = path;
    info_soon();
}

void Shell::info_soon() {  // info: something about it may have changed
    if (!m_info.out() || m_info_timer.connected()) return;
    m_info_timer = Glib::signal_timeout().connect([this] { look_info(); return false; },
                                                  60 + static_cast<unsigned>(std::min<std::size_t>(m_info_size >> 14, 2000)));
}

void Shell::look_info() {  // info
    m_info_timer.disconnect();
    if (!m_info.out()) return;
    if (m_info_work.running()) { m_info_again = true; return; }
    m_info_again = false;

    core::InfoAsk ask;
    ask.type = type_of;
    ask.usual = core::usual_indent(m_settings.get(core::choices::kIndent));
    ask.path = !m_info_of.empty() ? m_info_of : m_tab ? m_tab->doc.path : "";
    const auto tab = m_info_of.empty() ? m_tab : tab_of(core::tidy_path(ask.path));
    if (!ask.path.empty()) ask.shown_folder = with_tilde(fs::path(ask.path).parent_path().string());
    if (tab && !tab->asleep) {
        auto text = tab->pane.text();
        m_info_size = text.size();
        ask.open = std::make_shared<const core::OpenDoc>(core::OpenDoc{std::move(text), tab->format, tab->pane.indent(), tab->pane.language(), tab->doc.dirty});
    } else m_info_size = 0;

    m_info_work.start([ask](const std::function<bool()>&) { return core::file_info(ask); },
                      [this, path = ask.path](core::Info info) {
        if (m_info_again) { look_info(); return; }   // it is about another file by now, or an older text
        m_info_plain = std::move(info);
        m_info_path = path;
        paint_info();
        ask_commit();
    });
}

void Shell::paint_info() {  // info: with what git says under it
    core::Info info = m_info_plain;
    if (const auto* s = m_info_path.empty() ? nullptr : m_git.of(m_info_path); s && s->why.empty()) {
        core::InfoSection git{"Git", {}};
        if (!s->branch_name().empty()) git.rows.push_back({"Branch", s->branch_name()});
        const auto mark = s->mark(m_info_path);
        const bool asked = m_commit_key == commit_key();
        if (mark != core::GitMark::None) git.rows.push_back({"State", words_for(mark)});
        else if (asked) git.rows.push_back({"State", m_commit ? words_for(mark) : "Ignored: git doesn't keep it"});
        if (asked && m_commit) {
            git.rows.push_back({"Last commit", m_commit->subject});
            git.rows.push_back({"By", m_commit->author});
            git.rows.push_back({"On", core::time_words(m_commit->when)});
            git.rows.push_back({"Id", m_commit->id});
        }
        if (!git.rows.empty()) info.sections.push_back(std::move(git));
    }
    m_info.show(info);
}

std::string Shell::commit_key() const {  // info: what the last commit is asked of; "" if it can't have one
    const auto* s = m_info_path.empty() ? nullptr : m_git.of(m_info_path);
    if (!s || !s->why.empty() || s->head.empty()) return {};
    if (m_info_path != s->top && s->name_then(m_info_path).empty()) return {};
    return s->head + ":" + s->top + ":" + (m_info_path == s->top ? "" : s->name_then(m_info_path));
}

void Shell::ask_commit() {  // info: apart from the rest, for in a long history it takes a while
    const std::string key = commit_key();
    if (!m_info.out() || key.empty() || key == m_commit_key || m_commit_work.running()) return;
    const auto* s = m_git.of(m_info_path);
    m_commit_work.start([top = s->top, name = m_info_path == s->top ? "" : s->name_then(m_info_path)](const std::function<bool()>& stop) {
        return core::last_commit(top, name, stop);
    }, [this, key](std::optional<core::Commit> c) {
        m_commit = std::move(c);
        m_commit_key = key;
        paint_info();
        ask_commit();   // if it is about another file by now
    });
}

}  // namespace naomi
