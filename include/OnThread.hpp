#pragma once
#include <glibmm/dispatcher.h>
#include <glibmm/main.h>

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

// ─────────────────────────────────────────────────────────────────────────────
// OnThread<T> -- work that may take a moment, done on a thread, its answer given
// on the main loop. One at a time: ask running() first. Destroying it tells the
// work to stop and waits for that; the answer never comes then.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi {

template <class T>
class OnThread {
public:
    using Work = std::function<T(const std::function<bool()>& stop)>;
    using Done = std::function<void(T)>;

    OnThread() { m_news.connect([this] { arrived(); }); }

    bool running() const { return static_cast<bool>(m_done); }
    void start(Work work, Done done) {
        if (running()) return;
        m_done = std::move(done);
        m_thread = std::jthread([this, work = std::move(work)](std::stop_token enough) {   // the last one has ended
            auto r = work([&] { return enough.stop_requested(); });
            {
                const std::lock_guard hold(m_lock);
                m_result = std::move(r);
            }
            m_news.emit();
        });
    }

private:
    void arrived() {
        std::optional<T> r;
        {
            const std::lock_guard hold(m_lock);
            r.swap(m_result);
        }
        if (!r || !m_done) return;
        const Done done = std::exchange(m_done, nullptr);   // it may start the next
        done(std::move(*r));
    }

    Done             m_done;
    std::mutex       m_lock;      // guards the next one
    std::optional<T> m_result;
    Glib::Dispatcher m_news;
    std::jthread     m_thread;    // last: stopped and joined first
};

}  // namespace naomi
