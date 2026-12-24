#include "DiskWatch.hpp"
#include "Log.hpp"
#include "core/TextFile.hpp"

#include <giomm/file.h>
#include <glibmm/main.h>

namespace naomi {

Glib::RefPtr<Gio::FileMonitor> DiskWatch::watch(const std::string& path) {
    try {
        // GLib watches the folder for this name, so a file swapped in is seen too.
        auto m = Gio::File::create_for_path(path)->monitor_file(Gio::FileMonitorFlags::WATCH_MOVES);
        m->signal_changed().connect([this](const Glib::RefPtr<Gio::File>&, const Glib::RefPtr<Gio::File>&, Gio::FileMonitor::Event) {
            again(200);   // one write is several events: wait for the last of them
        });
        return m;
    } catch (const Glib::Error& e) {   // the window looks again whenever it comes to the front
        if (auto lg = log::get(log::Area::Io)) lg->warn("cannot watch '{}': {}", path, e.what());
        return {};
    }
}

void DiskWatch::follow(const std::string& path) {
    const std::string real = path.empty() ? "" : core::follow_links(path);
    if (path == m_path && real == m_real) return;
    m_path = path;
    m_real = real;
    m_soon.disconnect();
    m_file = path.empty() ? Glib::RefPtr<Gio::FileMonitor>() : watch(path);
    m_target = real.empty() || real == path ? Glib::RefPtr<Gio::FileMonitor>() : watch(real);
}

void DiskWatch::again(unsigned ms) {
    m_soon.disconnect();
    m_soon = Glib::signal_timeout().connect([this] {
        if (on_news) on_news();
        return false;
    }, ms);
}

}  // namespace naomi
