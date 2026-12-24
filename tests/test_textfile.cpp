#include "core/TextFile.hpp"
#include "selftest.hpp"

#include <csignal>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>

// Real files in a private folder. The rule behind every case: a user's file is
// either saved whole or not touched.

namespace fs = std::filesystem;
using namespace naomi::core;

namespace {

std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
void put(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }
mode_t mode(const fs::path& p) {
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0 ? st.st_mode & 07777 : 0;
}
std::size_t entries(const fs::path& dir) {
    return static_cast<std::size_t>(std::distance(fs::directory_iterator(dir), fs::directory_iterator{}));
}

}  // namespace

void test_text_file() {
    std::string tmpl = (fs::temp_directory_path() / "naomi_selftest_XXXXXX").string();
    if (!::mkdtemp(tmpl.data())) { check("a private folder", false); return; }
    const fs::path base = tmpl;
    const bool root = ::geteuid() == 0;

    TextFile t;
    Stamp now;
    std::string why;
    const auto open = [&](const fs::path& p) { t = {}; why.clear(); return read_text_file(p.string(), t, why); };
    const auto save = [&](const fs::path& p, const std::string& text) {
        why.clear();
        return write_text_file(p.string(), text, t.format, &t.stamp, now, why);
    };

    {   // The milestone's own case: edit a script, and it still runs.
        const fs::path d = base / "script", f = d / "build.sh";
        fs::create_directory(d);
        put(f, "#!/bin/sh\nexit 3\n");
        ::chmod(f.c_str(), 0755);
        check("script: opens", open(f) && t.text == "#!/bin/sh\nexit 3\n", why);
        check("script: saves", save(f, "#!/bin/sh\nexit 4\n") == Save::Ok, why);
        check("script: the new text is on disk", slurp(f) == "#!/bin/sh\nexit 4\n");
        check("script: still executable (0755)", mode(f) == 0755);
        const int rc = std::system(("'" + f.string() + "'").c_str());
        check("script: still runs", WIFEXITED(rc) && WEXITSTATUS(rc) == 4);
        check("script: nothing left beside it", entries(d) == 1);
        TextFile again;
        check("script: the new stamp matches what is on disk", read_text_file(f.string(), again, why) && again.stamp == now);
        ::chmod(f.c_str(), 0640);
        t.stamp = now;
        check("mode: an odd one survives too", save(f, "x") == Save::Ok && mode(f) == 0640, why);
        ::chmod(f.c_str(), 04755);
        check("mode: setuid bit survives", open(f) && save(f, "y") == Save::Ok && mode(f) == 04755, why);
    }
    {   // Unedited: open and save, the bytes don't move.
        const fs::path f = base / "dos.txt";
        const std::string bytes = "\xEF\xBB\xBFone\r\ntwo";
        put(f, bytes);
        check("unedited: byte for byte through the disk", open(f) && save(f, t.text) == Save::Ok && slurp(f) == bytes, why);
    }
    {   // Links.
        const fs::path d = base / "links", real = d / "sub" / "real.txt", link = d / "link.txt", two = d / "two.txt";
        fs::create_directories(d / "sub");
        put(real, "old\n");
        fs::create_symlink("sub/real.txt", link);
        fs::create_symlink("link.txt", two);
        check("symlink: opens through a chain", open(two) && t.text == "old\n", why);
        check("symlink: saves", save(two, "new\n") == Save::Ok, why);
        check("symlink: both are still links", fs::is_symlink(link) && fs::is_symlink(two));
        check("symlink: the real file has the text", slurp(real) == "new\n");
        fs::create_symlink("sub/later.txt", d / "dangling");
        t = {};
        check("symlink: a dangling one makes its target",
              save(d / "dangling", "hi") == Save::Ok && fs::is_symlink(d / "dangling") && slurp(d / "sub/later.txt") == "hi", why);
        fs::create_symlink("b", d / "a");
        fs::create_symlink("a", d / "b");
        check("symlink: a circle is refused", !open(d / "a") && save(d / "a", "x") == Save::Failed, why);

        put(d / "one", "old and longer\n");
        fs::create_hard_link(d / "one", d / "other");
        check("hard link: both names still share the file",
              open(d / "one") && save(d / "one", "new\n") == Save::Ok && slurp(d / "other") == "new\n" &&
                  fs::hard_link_count(d / "one") == 2, why);
    }
    {   // Extended attributes.
        const fs::path f = base / "tagged";
        put(f, "a");
        if (::setxattr(f.c_str(), "user.naomi", "kept", 4, 0) != 0) skip("xattr: survives a save", "not on this file system");
        else {
            char buf[8] = {};
            check("xattr: survives a save", open(f) && save(f, "b") == Save::Ok &&
                  ::getxattr(f.c_str(), "user.naomi", buf, sizeof buf) == 4 && std::string(buf) == "kept", why);
        }
    }
    {   // New files.
        const fs::path f = base / "new.txt";
        t = {};
        const mode_t was = ::umask(027);
        check("new: created", save(f, "hi\n") == Save::Ok && slurp(f) == "hi\n", why);
        check("new: ordinary permissions, less the umask", mode(f) == 0640);
        ::umask(was);
        check("new: if one has appeared meanwhile, ask", save(f, "mine") == Save::ChangedOnDisk && slurp(f) == "hi\n");
        check("new: a missing folder says so", save(base / "nope" / "a", "x") == Save::Failed && !why.empty(), why);
        const std::string longest(255, 'n');
        t = {};
        check("new: the longest name there is", save(base / longest, "x") == Save::Ok, why);
    }
    {   // Changed underneath us.
        const fs::path d = base / "moved", f = d / "a.txt";
        fs::create_directory(d);
        put(f, "one\n");
        check("changed: open", open(f));
        put(f, "two\n");
        check("changed: a save asks first", save(f, "mine\n") == Save::ChangedOnDisk, why);
        check("changed: and wrote nothing", slurp(f) == "two\n" && entries(d) == 1);
        check("changed: told to, it writes", write_text_file(f.string(), "mine\n", t.format, nullptr, now, why) == Save::Ok && slurp(f) == "mine\n");
        open(f);
        fs::last_write_time(f, fs::file_time_type::clock::now() + std::chrono::hours(1));
        check("changed: a mere touch is not a change", save(f, "more\n") == Save::Ok, why);
        open(f);
        fs::remove(f);
        check("changed: deleted counts", save(f, "x") == Save::ChangedOnDisk && !fs::exists(f));
    }
    {   // A write that dies half way. A file-size limit stands in for a full disk.
        const fs::path d = base / "full", f = d / "a.txt";
        fs::create_directory(d);
        put(f, "precious\n");
        open(f);
        std::signal(SIGXFSZ, SIG_IGN);
        rlimit old{};
        ::getrlimit(RLIMIT_FSIZE, &old);
        rlimit small = old;
        small.rlim_cur = 4096;
        ::setrlimit(RLIMIT_FSIZE, &small);
        const Save r = save(f, std::string(100000, 'x'));
        ::setrlimit(RLIMIT_FSIZE, &old);
        check("disk full: the save fails and says so", r == Save::Failed && !why.empty(), why);
        check("disk full: the original is whole", slurp(f) == "precious\n");
        check("disk full: no debris", entries(d) == 1);
    }
    if (root) {
        skip("read-only: folder and file", "running as root, who may write anywhere");
    } else {
        const fs::path d = base / "ro", f = d / "a.txt";
        fs::create_directory(d);
        put(f, "precious\n");
        open(f);
        ::chmod(d.c_str(), 0555);
        check("read-only folder: refused", save(f, "x") == Save::Failed, why);
        check("read-only folder: the original is whole", slurp(f) == "precious\n");
        ::chmod(d.c_str(), 0755);
        ::chmod(f.c_str(), 0444);
        check("read-only file: refused, not swapped out", save(f, "x") == Save::Failed && slurp(f) == "precious\n", why);
        ::chmod(f.c_str(), 0000);
        check("unreadable: says so", !open(f), why);
    }
    {   // What won't open.
        check("open: a missing file", !open(base / "nothing"), why);
        check("open: a folder", !open(base), why);
        ::mkfifo((base / "pipe").c_str(), 0600);
        check("open: a pipe is refused, not waited on", !open(base / "pipe"), why);
        put(base / "bin", std::string("\x7F" "ELF\0\0", 6));
        check("open: binary", !open(base / "bin"), why);
        put(base / "huge", "");
        fs::resize_file(base / "huge", kMaxFileBytes + 1);
        check("open: enormous", !open(base / "huge"), why);
    }
    std::error_code ec;
    fs::remove_all(base, ec);
}
