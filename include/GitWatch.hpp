#pragma once
#include "OnThread.hpp"
#include "core/Git.hpp"

#include <giomm/filemonitor.h>
#include <sigc++/connection.h>

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// GitWatch -- keeps core::GitState up to date for the repositories in view. git is
// asked on a thread, in a moment after something may have changed, and never more
// than a quarter of the time: in a huge repository the marks are late, not Naomi.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class GitWatch {
public:
    ~GitWatch() { m_soon.disconnect(); }

    void follow(const std::set<std::string>& places);   // the repositories these are in, and no others
    void soon();                                        // a file was written, the window came to the front

    const core::GitState* of(const std::string& path) const;   // of the repository it is in; null: none, or not known yet
    const core::GitState* at(const std::string& top) const;    // of this very folder

    std::function<void()> on_news;
    std::function<void(const std::string& why)> on_trouble;    // once for each

private:
    void look();
    void watch();

    std::map<std::string, core::GitState> m_states;   // by top; the ones being asked for the first time are not here
    std::set<std::string>                 m_tops, m_told;
    std::map<std::string, Glib::RefPtr<Gio::FileMonitor>> m_watches;
    bool             m_again = false;                 // news came while git was busy
    unsigned         m_took = 0;                      // ms, the last time
    sigc::connection m_soon;
    OnThread<std::vector<core::GitState>> m_work;
};

}  // namespace naomi
