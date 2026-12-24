#include "FormatRun.hpp"

#include <glibmm/main.h>

#include <utility>

namespace naomi {

FormatRun::FormatRun() { m_news.connect([this] { arrived(); }); }

void FormatRun::start(core::FormatJob job, Done done) {
    stop();
    m_done = std::move(done);
    const int run = m_run;
    m_thread = std::jthread([this, run, job = std::move(job)](std::stop_token enough) {   // the last one stops first
        auto r = core::format(job, [&] { return enough.stop_requested(); });
        {
            const std::lock_guard hold(m_lock);
            m_result = std::move(r);
            m_result_run = run;
        }
        m_news.emit();
    });
}

void FormatRun::stop() {
    ++m_run;
    m_thread.request_stop();
    m_done = nullptr;
}

void FormatRun::arrived() {
    core::Formatted r;
    {
        const std::lock_guard hold(m_lock);
        if (m_result_run != m_run || !m_done) return;
        r = std::move(m_result);
    }
    const Done done = std::exchange(m_done, nullptr);
    done(r);
    // `done` may hold the last of the tab this is part of: not from in here.
    Glib::signal_idle().connect_once([done] {});
}

}  // namespace naomi
