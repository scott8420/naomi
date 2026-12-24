#include "core/Files.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <utility>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace naomi::core {

namespace {

std::string quoted(const std::string& path) { return "“" + fs::path(path).filename().string() + "”"; }

std::string reason(int err) {
    switch (err) {
        case EEXIST: case ENOTEMPTY: return "There is already something there.";
        case ENOSPC: case EDQUOT:    return "The disk is full.";
        case EROFS:                  return "That disk is read-only.";
        case EACCES: case EPERM:     return "You don't have permission.";
        case ENOENT:                 return "It is not there any more, or its folder isn't.";
        case ENAMETOOLONG:           return "The name is too long.";
        case EINVAL:                 return "A folder can't go inside itself.";
        default:                     return std::string(std::strerror(err)) + ".";
    }
}

// lstat: a link that points at nothing is still something.
bool there(const std::string& path) {
    struct stat st{};
    return ::lstat(path.c_str(), &st) == 0;
}

}  // namespace

// ── The disk ───────────────────────────────────────────────────────────────

bool move_file(const std::string& from, const std::string& to, std::string& why) {
    if (::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0) return true;
    int err = errno;
    // Some network and FUSE disks can't promise "not over anything": look, then move.
    if (err == EINVAL || err == ENOSYS)
        err = there(to) ? EEXIST : ::rename(from.c_str(), to.c_str()) == 0 ? 0 : errno;
    if (err == 0) return true;
    why = reason(err);
    return false;
}

bool copy_file_whole(const std::string& from, const std::string& to, std::string& why) {
    // Beside the new name first, so a full disk never leaves half a file under it.
    std::string tmp = (fs::path(to).parent_path() / ".copy.naomi-XXXXXX").string();
    const int fd = ::mkostemp(tmp.data(), O_CLOEXEC);
    if (fd < 0) { why = reason(errno); return false; }
    ::close(fd);
    std::error_code ec, ec2;
    fs::copy_file(from, tmp, fs::copy_options::overwrite_existing, ec);   // over our own temporary file
    if (!ec) {
        const auto s = fs::status(from, ec);
        if (!ec) fs::permissions(tmp, s.permissions(), ec);
    }
    if (ec) why = fs::is_regular_file(from, ec2) ? ec.message() + "." : "Only files can be duplicated.";
    if (!ec && move_file(tmp, to, why)) return true;
    ::unlink(tmp.c_str());
    return false;
}

std::string find_in_trash(const std::vector<std::string>& folders, std::uint64_t device, std::uint64_t inode) {
    for (const auto& folder : folders) {
        std::error_code ec;
        fs::directory_iterator it(folder, ec);
        for (const fs::directory_iterator end; !ec && it != end; it.increment(ec)) {
            struct stat st{};
            if (::lstat(it->path().c_str(), &st) == 0 && st.st_dev == device && st.st_ino == inode)
                return it->path().string();
        }
    }
    return {};
}

bool take_from_trash(const std::string& binned, const std::string& to, std::string& why) {
    if (binned.empty()) { why = "Naomi can't tell where it is in the Trash. Open the Trash to put it back."; return false; }
    if (!there(binned)) { why = "It is not in the Trash any more."; return false; }
    if (!move_file(binned, to, why)) return false;
    const fs::path p(binned);
    ::unlink((p.parent_path().parent_path() / "info" / (p.filename().string() + ".trashinfo")).c_str());
    return true;
}

// ── Names ──────────────────────────────────────────────────────────────────

std::string name_trouble(const std::string& folder, const std::string& name, const std::string& now) {
    if (name.empty()) return "It needs a name.";
    if (name == "." || name == "..") return "That name means a folder already.";
    if (name.find('/') != std::string::npos) return "A name can't have a / in it.";
    if (name.find('\0') != std::string::npos) return "That is not a name.";
    if (name.size() > 255) return "The name is too long.";
    if (name != now && there((fs::path(folder) / name).string())) return "There is already a “" + name + "” here.";
    return {};
}

std::string copy_name(const std::string& path) {
    const fs::path p(path);
    const std::string stem = p.stem().string(), ext = p.extension().string();
    for (int i = 1;; ++i) {
        const std::string tail = i == 1 ? " (copy)" : " (copy " + std::to_string(i) + ")";
        const auto to = p.parent_path() / (stem + tail + ext);
        if (!there(to.string())) return to.string();
    }
}

// ── The store ──────────────────────────────────────────────────────────────

Files::Id Files::add(Record r) {
    const Id id = "file/" + std::to_string(m_next++);
    m_records[id] = std::move(r);
    return id;
}

Files::Id Files::here(const std::string& path)    { Record r; r.at = path; return add(std::move(r)); }
Files::Id Files::new_file()                       { Record r; r.make = Make::File; return add(std::move(r)); }
Files::Id Files::new_folder()                     { Record r; r.make = Make::Folder; return add(std::move(r)); }
Files::Id Files::copy_of(const std::string& path) { Record r; r.make = Make::Copy; r.source = path; return add(std::move(r)); }

std::string Files::trouble() { return std::exchange(m_trouble, {}); }

std::optional<std::string> Files::get(const Id& id) const {
    const auto it = m_records.find(id);
    return it == m_records.end() || it->second.at.empty() ? std::nullopt : std::optional(it->second.at);
}

void Files::put(const Id& id, const std::optional<std::string>& v) {
    if (m_door && !m_door()) ++m_strays;
    const auto it = m_records.find(id);
    if (it == m_records.end()) return;
    Record& r = it->second;
    const std::string from = r.at, to = v.value_or("");
    if (from == to) return;

    std::string why;
    bool ok = false;
    if (to.empty()) {
        std::string where;
        ok = there(from) && m_to_trash(from, where, why);
        if (ok) { r.binned = where; r.in_trash = true; }
        else if (why.empty()) why = "It is not there any more.";
    } else if (!from.empty()) {
        ok = move_file(from, to, why);
    } else if (r.in_trash) {
        ok = take_from_trash(r.binned, to, why);
        if (ok) { r.binned.clear(); r.in_trash = false; }
    } else if (r.make == Make::File) {
        const int fd = ::open(to.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
        ok = fd >= 0;
        if (ok) ::close(fd);
        else why = reason(errno);
    } else if (r.make == Make::Folder) {
        ok = ::mkdir(to.c_str(), 0777) == 0;
        if (!ok) why = reason(errno);
    } else if (r.make == Make::Copy) {
        ok = copy_file_whole(r.source, to, why);
    }
    if (!ok) { m_trouble = quoted(from.empty() ? to : from) + ": " + why; return; }
    r.at = to;
    if (m_changed) m_changed(from, to);
}

}  // namespace naomi::core
