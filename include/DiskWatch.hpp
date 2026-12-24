#pragma once
#include <giomm/filemonitor.h>
#include <sigc++/connection.h>

#include <functional>
#include <string>

// DiskWatch -- says when something wrote to one file, or took it away. Only that
// it happened: what to do about it is core/DiskNews.
namespace naomi {

class DiskWatch {
public:
    ~DiskWatch() { m_soon.disconnect(); }
    void follow(const std::string& path);   // instead of the last one; "" stops
    void again(unsigned ms);                // on_news once more, a little later
    std::function<void()> on_news;

private:
    Glib::RefPtr<Gio::FileMonitor> watch(const std::string& path);

    std::string                    m_path, m_real;
    Glib::RefPtr<Gio::FileMonitor> m_file, m_target;   // the name, and what it links to
    sigc::connection               m_soon;
};

}  // namespace naomi
