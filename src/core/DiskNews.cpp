#include "core/DiskNews.hpp"

#include <cerrno>
#include <sys/stat.h>

namespace naomi::core {

News disk_news(const std::string& path, const Stamp& was, const std::string& mine, bool unsaved, TextFile& now, std::string& why) {
    now = {};
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0)
        return (errno == ENOENT || errno == ENOTDIR) && was.exists ? News::Gone : News::Nothing;
    std::string bytes, dont_care;
    if (!read_bytes(path, bytes, kMaxFileBytes, dont_care)) return News::Nothing;
    now.stamp = stamp_of(bytes);
    const bool same = now.stamp == was;
    if (same && !unsaved) return News::Nothing;
    if (!decode(bytes, now.text, now.format, why)) return same ? News::Nothing : News::NotText;
    if (now.text == mine) return News::Agree;
    if (same) return News::Nothing;
    return unsaved ? News::Ask : News::Reload;
}

Glance glance(const std::string& path) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) return {};
    return {st.st_dev, st.st_ino, static_cast<std::uint64_t>(st.st_size),
            st.st_mtim.tv_sec, st.st_mtim.tv_nsec, st.st_ctim.tv_sec, st.st_ctim.tv_nsec};
}

}  // namespace naomi::core
