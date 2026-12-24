#include "GitWatch.hpp"

#include "Log.hpp"
#include "core/Workspace.hpp"

#include <giomm/file.h>
#include <glibmm/main.h>

#include <algorithm>
#include <chrono>
#include <utility>

namespace naomi {

void GitWatch::follow(const std::set<std::string>& places) {
    std::set<std::string> tops;
    for (const auto& p : places) if (auto top = core::git_top(p); !top.empty()) tops.insert(std::move(top));
    if (tops == m_tops) return;
    const bool more = std::any_of(tops.begin(), tops.end(), [this](const auto& t) { return !m_tops.contains(t); });
    m_tops = std::move(tops);
    const auto gone = std::erase_if(m_states, [this](const auto& s) { return !m_tops.contains(s.first); });
    watch();
    if (more) look();
    if (gone > 0 && on_news) on_news();
}

void GitWatch::soon() {
    if (m_tops.empty() || m_soon.connected()) return;
    m_soon = Glib::signal_timeout().connect([this] { look(); return false; }, std::max(250u, 3 * m_took));
}

void GitWatch::look() {
    if (m_tops.empty()) return;
    if (m_work.running()) { m_again = true; return; }
    m_again = false;
    const auto began = std::chrono::steady_clock::now();
    m_work.start([tops = m_tops](const std::function<bool()>& stop) {
        std::vector<core::GitState> out;
        for (const auto& top : tops) if (!stop()) out.push_back(core::git_state(top, stop));
        return out;
    }, [this, began](std::vector<core::GitState> states) {
        m_took = static_cast<unsigned>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count());
        for (auto& s : states) {
            if (!m_tops.contains(s.top)) continue;
            if (!s.why.empty()) {
                if (auto lg = log::get(log::Area::Io)) lg->warn("git in '{}': {}", s.top, s.why);
                m_states.erase(s.top);
                if (m_told.insert(s.why).second && on_trouble) on_trouble(s.why);
            } else m_states[s.top] = std::move(s);
        }
        if (on_news) on_news();
        if (std::exchange(m_again, false)) soon();
    });
}

const core::GitState* GitWatch::at(const std::string& top) const {
    const auto it = m_states.find(top);
    return it == m_states.end() ? nullptr : &it->second;
}

const core::GitState* GitWatch::of(const std::string& path) const {
    const std::string* best = nullptr;   // one inside another: the inner one's
    for (const auto& top : m_tops) if (core::is_inside(path, top) && (!best || top.size() > best->size())) best = &top;
    return best ? at(*best) : nullptr;
}

// A commit, a checkout or an add in a terminal: all of them write there.
void GitWatch::watch() {
    std::map<std::string, Glib::RefPtr<Gio::FileMonitor>> now;
    for (const auto& top : m_tops) {
        const auto folder = core::git_folder(top);
        if (folder.empty()) continue;
        if (const auto it = m_watches.find(folder); it != m_watches.end()) { now.insert(*it); continue; }
        try {
            auto m = Gio::File::create_for_path(folder)->monitor_directory();
            m->signal_changed().connect([this](const Glib::RefPtr<Gio::File>& file, const Glib::RefPtr<Gio::File>&, Gio::FileMonitor::Event) {
                if (file && !file->get_basename().ends_with(".lock")) soon();
            });
            now[folder] = m;
        } catch (const Glib::Error& e) {
            if (auto lg = log::get(log::Area::Io)) lg->warn("cannot watch '{}': {}", folder, e.what());
        }
    }
    m_watches = std::move(now);
}

}  // namespace naomi
