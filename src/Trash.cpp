#include "Trash.hpp"
#include "core/Files.hpp"

#include <giomm/file.h>
#include <glibmm/miscutils.h>

#include <filesystem>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

namespace naomi {

bool to_trash(const std::string& path, std::string& where, std::string& why) {
    where.clear();
    struct stat st{};
    const bool known = ::lstat(path.c_str(), &st) == 0;

    // GIO doesn't say where it put it: the home Trash, or one at the top of
    // that disk (freedesktop.org Trash spec). It is a move, so the file keeps
    // its number and can be recognised.
    std::vector<std::string> bins = {Glib::build_filename(Glib::get_user_data_dir(), "Trash", "files")};
    std::filesystem::path top = std::filesystem::path(path).parent_path();
    for (struct stat up{}; top != top.parent_path(); top = top.parent_path())
        if (::stat(top.parent_path().c_str(), &up) != 0 || up.st_dev != st.st_dev) break;
    const std::string uid = std::to_string(::getuid());
    bins.push_back((top / ".Trash" / uid / "files").string());
    bins.push_back((top / (".Trash-" + uid) / "files").string());

    try {
        Gio::File::create_for_path(path)->trash();
    } catch (const Glib::Error& e) {
        why = std::string(e.what()) + ".";
        return false;
    }
    if (known) where = core::find_in_trash(bins, st.st_dev, st.st_ino);
    return true;
}

}  // namespace naomi
