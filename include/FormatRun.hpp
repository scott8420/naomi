#pragma once
#include "core/Formatters.hpp"

#include <glibmm/dispatcher.h>

#include <functional>
#include <mutex>
#include <thread>

// ─────────────────────────────────────────────────────────────────────────────
// FormatRun -- core::format on a thread, its answer on the main loop. One at a
// time: a new one, or stop(), and the old one's answer never comes.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

class FormatRun {
public:
    using Done = std::function<void(const core::Formatted&)>;

    FormatRun();
    void start(core::FormatJob job, Done done);
    void stop();
    bool running() const { return static_cast<bool>(m_done); }

private:
    void arrived();

    Done              m_done;
    int               m_run = 0;       // which one is wanted
    std::mutex        m_lock;          // guards the two below
    core::Formatted   m_result;
    int               m_result_run = 0;
    Glib::Dispatcher  m_news;
    std::jthread      m_thread;        // last: stopped and joined first
};

}  // namespace naomi
