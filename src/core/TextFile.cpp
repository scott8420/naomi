#include "core/TextFile.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <vector>

#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>

// TextFile.cpp -- the disk half of core/TextFile. POSIX calls, because
// std::fstream can't keep mode bits, can't fsync and hides why it failed.

namespace fs = std::filesystem;

namespace naomi::core {

namespace {

struct Fd {
    int fd = -1;
    explicit Fd(int f) : fd(f) {}
    ~Fd() { if (fd >= 0) ::close(fd); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    bool close() { const int f = fd; fd = -1; return ::close(f) == 0; }
};

std::string reason(int err) {
    switch (err) {
        case ENOSPC: case EDQUOT: return "The disk is full.";
        case EROFS:               return "That disk is read-only.";
        case EACCES: case EPERM:  return "You don't have permission.";
        case ENOENT:              return "The file or its folder is not there.";
        case ENOTDIR:             return "Part of that path is a file, not a folder.";
        case ENAMETOOLONG:        return "The name is too long.";
        case EFBIG:               return "The file is too big to be written there.";
        default:                  return std::string(std::strerror(err)) + ".";
    }
}

// 0, or an errno.
int read_all(int fd, std::string& out, std::size_t most = kMaxFileBytes) {
    std::vector<char> buf(1 << 16);
    for (;;) {
        const ssize_t n = ::read(fd, buf.data(), buf.size());
        if (n < 0) { if (errno == EINTR) continue; return errno; }
        if (n == 0) return 0;
        out.append(buf.data(), static_cast<std::size_t>(n));
        if (out.size() > most) return EFBIG;
    }
}

int write_all(int fd, const std::string& bytes) {
    std::size_t at = 0;
    while (at < bytes.size()) {
        const ssize_t n = ::write(fd, bytes.data() + at, bytes.size() - at);
        if (n < 0) { if (errno == EINTR) continue; return errno; }
        at += static_cast<std::size_t>(n);
    }
    return ::fsync(fd) == 0 ? 0 : errno;
}

// Is `path` still what `want` says? A file that can't be read counts as changed.
bool same_on_disk(const std::string& path, const Stamp& want) {
    // NONBLOCK: a pipe put in the file's place must not hang the save.
    Fd f(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    if (f.fd < 0) return errno == ENOENT && !want.exists;
    std::string bytes;
    return want.exists && read_all(f.fd, bytes) == 0 && stamp_of(bytes) == want;
}

// ACLs, SELinux label, user.* -- best effort: a file system without them has
// nothing to lose.
void copy_xattrs(int from, int to) {
    const ssize_t n = ::flistxattr(from, nullptr, 0);
    if (n <= 0) return;
    std::vector<char> names(static_cast<std::size_t>(n));
    const ssize_t got = ::flistxattr(from, names.data(), names.size());
    for (ssize_t i = 0; i < got; i += static_cast<ssize_t>(std::strlen(&names[static_cast<std::size_t>(i)])) + 1) {
        const char* name = &names[static_cast<std::size_t>(i)];
        const ssize_t len = ::fgetxattr(from, name, nullptr, 0);
        if (len < 0) continue;
        std::vector<char> v(static_cast<std::size_t>(len) + 1);
        const ssize_t have = ::fgetxattr(from, name, v.data(), v.size());
        if (have >= 0) (void)::fsetxattr(to, name, v.data(), static_cast<std::size_t>(have), 0);
    }
}

// ".build.sh.naomi-XXXXXX" beside the target: same disk, so the swap is atomic.
std::string temp_template(const fs::path& target) {
    std::string name = target.filename().string();
    if (name.size() > 200) name.resize(200);   // the whole name must fit in 255
    return (target.parent_path() / ("." + name + ".naomi-XXXXXX")).string();
}

}  // namespace

Stamp stamp_of(const std::string& bytes) {
    std::uint64_t h = 14695981039346656037ull;   // FNV-1a
    for (const char c : bytes) { h ^= static_cast<unsigned char>(c); h *= 1099511628211ull; }
    return {true, bytes.size(), h};
}

std::string follow_links(const std::string& path) {
    fs::path p = fs::absolute(path);
    for (int i = 0; i < 40; ++i) {
        std::error_code ec;
        if (!fs::is_symlink(fs::symlink_status(p, ec))) return p.string();
        const fs::path to = fs::read_symlink(p, ec);
        if (ec) return p.string();
        p = to.is_absolute() ? to : p.parent_path() / to;
    }
    return {};
}

bool read_bytes(const std::string& path, std::string& bytes, std::size_t most, std::string& why) {
    bytes.clear();
    Fd f(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));   // a pipe must not hang us
    if (f.fd < 0) { why = reason(errno); return false; }
    struct stat st{};
    if (::fstat(f.fd, &st) != 0) { why = reason(errno); return false; }
    if (!S_ISREG(st.st_mode)) { why = "That is not an ordinary file."; return false; }
    const int err = read_all(f.fd, bytes, most);
    if (err != 0) why = reason(err);
    return err == 0;
}

bool replace_private_file(const std::string& path, const std::string& bytes, std::string& why) {
    std::string tmp = temp_template(path);
    Fd out(::mkostemp(tmp.data(), O_CLOEXEC));   // 0600
    if (out.fd < 0) { why = reason(errno); return false; }
    int err = write_all(out.fd, bytes);
    if (!out.close() && err == 0) err = errno;
    if (err == 0 && ::rename(tmp.c_str(), path.c_str()) != 0) err = errno;
    if (err != 0) {
        ::unlink(tmp.c_str());
        why = reason(err);
        return false;
    }
    Fd dir(::open(fs::path(path).parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (dir.fd >= 0) (void)::fsync(dir.fd);
    return true;
}

bool read_text_file(const std::string& path, TextFile& out, std::string& why) {
    // NONBLOCK: opening a named pipe would otherwise wait forever for a writer.
    Fd f(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    if (f.fd < 0) { why = reason(errno); return false; }
    struct stat st{};
    if (::fstat(f.fd, &st) != 0) { why = reason(errno); return false; }
    if (S_ISDIR(st.st_mode))  { why = "That is a folder, not a file."; return false; }
    if (!S_ISREG(st.st_mode)) { why = "That is a device or a pipe, not a file."; return false; }

    std::string bytes;
    const int err = st.st_size > static_cast<off_t>(kMaxFileBytes) ? EFBIG : read_all(f.fd, bytes);
    if (err == EFBIG) {
        why = "It is larger than " + std::to_string(kMaxFileBytes >> 20) + " MB, which is more than Naomi will open.";
        return false;
    }
    if (err != 0) { why = reason(err); return false; }

    TextFile t;
    if (!decode(bytes, t.text, t.format, why)) return false;
    t.stamp = stamp_of(bytes);
    out = std::move(t);
    return true;
}

Save write_text_file(const std::string& path, const std::string& text, const Format& format,
                     const Stamp* expected, Stamp& now, std::string& why) {
    std::string bytes;
    if (!encode(text, format, bytes, why)) return Save::CannotEncode;

    const std::string target = follow_links(path);
    if (target.empty()) { why = "That link points at itself."; return Save::Failed; }

    // What is there now, if anything.
    struct stat st{};
    const bool exists = ::stat(target.c_str(), &st) == 0;
    if (!exists && errno != ENOENT) { why = reason(errno); return Save::Failed; }
    if (exists && !S_ISREG(st.st_mode)) { why = "That is not an ordinary file."; return Save::Failed; }
    // A swap needs only the folder's permission, so it would walk straight over
    // a read-only file. Respect it.
    if (exists && ::access(target.c_str(), W_OK) != 0) {
        why = errno == EACCES ? "The file is read-only." : reason(errno);
        return Save::Failed;
    }

    // 1. The whole new file, beside the old one, on the disk for real.
    std::string tmp = temp_template(target);
    Fd out(::mkostemp(tmp.data(), O_CLOEXEC));
    if (out.fd < 0) {
        why = errno == EACCES || errno == EPERM ? "The folder is read-only." : reason(errno);
        return Save::Failed;
    }
    const auto fail = [&](Save r, std::string w) {
        ::unlink(tmp.c_str());
        why = std::move(w);
        return r;
    };
    if (const int err = write_all(out.fd, bytes)) return fail(Save::Failed, reason(err));

    // 2. Dressed like the old one.
    bool swap = true;
    if (exists) {
        // Another owner that can't be kept, or a second name for the same file
        // (a hard link): a swap would lose that, so write into the file itself.
        struct stat mine{};
        if (::fstat(out.fd, &mine) != 0) return fail(Save::Failed, reason(errno));
        swap = st.st_nlink == 1 &&
               ((st.st_uid == mine.st_uid && st.st_gid == mine.st_gid) ||
                ::fchown(out.fd, st.st_uid, st.st_gid) == 0);
        Fd old(::open(target.c_str(), O_RDONLY | O_CLOEXEC));
        if (old.fd >= 0) copy_xattrs(old.fd, out.fd);
        if (::fchmod(out.fd, st.st_mode & 07777) != 0 && swap) return fail(Save::Failed, reason(errno));
    } else {
        const mode_t mask = ::umask(0);
        ::umask(mask);
        ::fchmod(out.fd, 0666 & ~mask);
    }
    if (!out.close()) return fail(Save::Failed, reason(errno));

    // 3. Last look: is the file still the one that was opened?
    if (expected && !same_on_disk(target, *expected))
        return fail(Save::ChangedOnDisk, "The file changed on disk since it was opened.");

    // 4. In it goes.
    if (swap) {
        if (::rename(tmp.c_str(), target.c_str()) != 0) return fail(Save::Failed, reason(errno));
        // The rename itself reaches the disk with the folder.
        Fd dir(::open(fs::path(target).parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
        if (dir.fd >= 0) (void)::fsync(dir.fd);
    } else {
        Fd in(::open(target.c_str(), O_WRONLY | O_CLOEXEC));
        if (in.fd < 0) return fail(Save::Failed, reason(errno));
        int err = write_all(in.fd, bytes);
        if (err == 0 && ::ftruncate(in.fd, static_cast<off_t>(bytes.size())) != 0) err = errno;
        if (err != 0) {   // keep the copy: it is the only whole one
            why = reason(err) + " Your text is safe in " + tmp + ".";
            return Save::Failed;
        }
        ::unlink(tmp.c_str());
    }
    now = stamp_of(bytes);
    return Save::Ok;
}

}  // namespace naomi::core
