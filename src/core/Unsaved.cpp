#include "core/Unsaved.hpp"

#include "json.hpp"

#include <algorithm>
#include <cerrno>
#include <filesystem>
#include <type_traits>
#include <utility>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;
using nlohmann::json;

namespace naomi::core {

namespace {

constexpr const char* kEnding = ".unsaved";
constexpr std::size_t kMost = 1024u * 1024 * 1024;   // ours, so only a guard against nonsense

bool is_kept(const fs::path& p) { return p.extension() == kEnding; }

// The path is bytes, and JSON is UTF-8: a name that isn't goes in as numbers.
json path_json(const std::string& path) {
    if (valid_utf8(path)) return path;
    json bytes = json::array();
    for (const char c : path) bytes.push_back(static_cast<unsigned char>(c));
    return bytes;
}
std::string path_from(const json& j) {
    if (j.is_string()) return j.get<std::string>();
    std::string out;
    if (j.is_array())
        for (const auto& b : j) if (b.is_number_integer()) out += static_cast<char>(b.get<int>());
    return out;
}

template <class T>
T value(const json& j, const char* key, T fallback) {
    const auto it = j.find(key);
    if (it == j.end()) return fallback;
    if constexpr (std::is_same_v<T, bool>) return it->is_boolean() ? it->template get<bool>() : fallback;
    else return it->is_number_integer() ? it->template get<T>() : fallback;
}

void sweep(const std::string& dir) {   // a run with nothing kept in it: its lock, half-written temporaries, itself
    std::error_code ec;
    std::vector<fs::path> rest;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (is_kept(it->path())) return;
        if (name == "lock" || (name.starts_with(".") && name.find(".naomi-") != std::string::npos)) rest.push_back(it->path());
    }
    if (ec) return;
    for (const auto& p : rest) fs::remove(p, ec);
    ::rmdir(dir.c_str());   // not remove_all: anything else in there isn't ours
}

}  // namespace

// ── One file ───────────────────────────────────────────────────────────────

bool keep_unsaved(const Unsaved& u, std::string& why) {
    const json head = {{"naomi", 1},
                       {"path", path_json(u.path)},
                       {"encoding", static_cast<int>(u.format.encoding)},
                       {"bom", u.format.bom},
                       {"eol", static_cast<int>(u.format.eol)},
                       {"exists", u.stamp.exists},
                       {"size", u.stamp.size},
                       {"hash", u.stamp.hash},
                       {"line", u.line},
                       {"column", u.column}};
    return replace_private_file(u.file, head.dump() + "\n" + u.text, why);
}

bool read_unsaved(const std::string& file, Unsaved& u, std::string& why) {
    std::string bytes;
    if (!read_bytes(file, bytes, kMost, why)) return false;
    Unsaved out;
    out.file = file;
    struct stat st{};
    if (::stat(file.c_str(), &st) == 0) out.when = st.st_mtime;

    const auto end = bytes.find('\n');
    const json head = end == std::string::npos ? json() : json::parse(bytes.substr(0, end), nullptr, false);
    if (head.is_object() && head.contains("naomi")) {
        out.path = head.contains("path") ? path_from(head["path"]) : "";
        out.format.encoding = static_cast<Encoding>(std::clamp(value(head, "encoding", 0), 0, static_cast<int>(Encoding::Windows1252)));
        out.format.bom = value(head, "bom", false);
        out.format.eol = static_cast<Eol>(std::clamp(value(head, "eol", 0), 0, static_cast<int>(Eol::Mixed)));
        out.stamp.exists = value(head, "exists", false);
        out.stamp.size = value<std::uint64_t>(head, "size", 0);
        out.stamp.hash = value<std::uint64_t>(head, "hash", 0);
        out.line = std::max(1, value(head, "line", 1));
        out.column = std::max(1, value(head, "column", 1));
        bytes.erase(0, end + 1);
    }   // else: whatever happened to its first line, the words are still somebody's
    if (!valid_utf8(bytes) || bytes.find('\0') != std::string::npos) { why = "It is damaged."; return false; }
    out.text = std::move(bytes);
    u = std::move(out);
    return true;
}

void forget_unsaved(const std::string& file) { ::unlink(file.c_str()); }

bool worth_offering(const Unsaved& u) {
    if (u.path.empty()) return !u.text.empty();
    TextFile now;
    std::string why;
    return !read_text_file(u.path, now, why) || now.text != u.text;
}

std::string describe(const Unsaved& u) {
    if (!u.path.empty()) {
        const fs::path p(u.path);
        return "“" + p.filename().string() + "” in " + p.parent_path().string();
    }
    constexpr std::size_t kShown = 40;
    const auto from = u.text.find_first_not_of(" \t\r\n");
    if (from == std::string::npos) return "Untitled";
    std::string words = u.text.substr(from, u.text.find_first_of("\r\n", from) - from);
    if (words.size() > kShown) {
        std::size_t n = kShown;
        while (n > 0 && (static_cast<unsigned char>(words[n]) & 0xC0) == 0x80) --n;
        words = words.substr(0, n) + "…";
    }
    return "Untitled: “" + words + "”";
}

// ── The folder ─────────────────────────────────────────────────────────────

int UnsavedRooms::take(const std::string& dir) {
    const std::string file = dir + "/lock";
    const int fd = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return -1;
    struct stat st{};
    // No links left: another Naomi swept this folder between our two calls.
    if (::flock(fd, LOCK_EX | LOCK_NB) == 0 && ::fstat(fd, &st) == 0 && st.st_nlink > 0) return fd;
    ::close(fd);
    return -1;
}

void UnsavedRooms::leave(Room& r) {
    if (r.lock < 0) return;
    sweep(r.dir);   // while it is still ours
    ::close(r.lock);
    r = {};
}

std::vector<Unsaved> UnsavedRooms::left_behind(std::vector<std::string>& unreadable) {
    std::vector<Unsaved> out;
    std::error_code ec;
    std::vector<std::string> dirs;
    for (fs::directory_iterator it(m_root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code none;
        if (it->path().filename().string().starts_with("run-") && it->is_directory(none)) dirs.push_back(it->path().string());
    }
    for (const auto& dir : dirs) {
        if (dir == m_mine.dir) continue;
        Room room{dir, take(dir)};
        if (room.lock < 0) continue;   // alive
        bool any = false;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            if (!is_kept(it->path())) continue;
            any = true;
            Unsaved u;
            std::string why;
            if (read_unsaved(it->path().string(), u, why)) out.push_back(std::move(u));
            else unreadable.push_back(it->path().string());
        }
        if (any) m_old.push_back(room);
        else leave(room);
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return std::pair(a.when, a.file) < std::pair(b.when, b.file); });
    return out;
}

std::string UnsavedRooms::new_file(std::string& why) {
    for (int tries = 0; m_mine.lock < 0 && tries < 5; ++tries) {
        std::error_code ec;
        fs::create_directories(m_root, ec);
        ::chmod(m_root.c_str(), 0700);   // what you type is nobody else's business
        std::string dir = m_root + "/run-XXXXXX";
        if (!::mkdtemp(dir.data())) {
            why = std::error_code(errno, std::generic_category()).message() + ": " + m_root;
            return {};
        }
        m_mine = {dir, take(dir)};
        if (m_mine.lock < 0) sweep(dir);
    }
    if (m_mine.lock < 0) { m_mine = {}; why = "Its folder could not be locked: " + m_root; return {}; }
    return m_mine.dir + "/" + std::to_string(m_next++) + kEnding;
}

void UnsavedRooms::close() {
    for (auto& r : m_old) leave(r);
    m_old.clear();
    leave(m_mine);
}

// ── The thread ─────────────────────────────────────────────────────────────

Keeper::Keeper(std::function<void(const std::string&)> news)
    : m_news(std::move(news)), m_thread([this](std::stop_token enough) { run(enough); }) {}

Keeper::~Keeper() { finish(); }

void Keeper::keep(Unsaved u) {
    const std::lock_guard hold(m_lock);
    const std::string file = u.file;
    m_waiting[file] = std::move(u);
    m_more.notify_one();
}

void Keeper::forget(const std::string& file) {
    const std::lock_guard hold(m_lock);
    m_waiting[file] = std::nullopt;
    m_more.notify_one();
}

void Keeper::finish() {
    std::unique_lock hold(m_lock);
    m_idle.wait(hold, [this] { return m_waiting.empty() && !m_busy; });
}

void Keeper::run(std::stop_token enough) {
    std::string last;
    std::unique_lock hold(m_lock);
    while (m_more.wait(hold, enough, [this] { return !m_waiting.empty(); })) {
        const auto job = m_waiting.extract(m_waiting.begin());
        m_busy = true;
        hold.unlock();
        std::string why;
        if (!job.mapped()) forget_unsaved(job.key());
        else if ((keep_unsaved(*job.mapped(), why), why != last) && m_news) m_news(why);
        if (job.mapped()) last = why;
        hold.lock();
        m_busy = false;
        if (m_waiting.empty()) m_idle.notify_all();
    }
}

}  // namespace naomi::core
