#include "core/Workspace.hpp"

#include <algorithm>
#include <filesystem>

namespace fs = std::filesystem;

namespace naomi::core {

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }
char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

std::string child(const std::string& folder, const std::string& name) {
    return folder == "/" ? "/" + name : folder + "/" + name;
}

}  // namespace

bool hidden_entry(const std::string& name, bool folder, bool show_all) {
    // ".build.sh.naomi-a1B2c3", there for a moment while saving
    const auto tmp = name.rfind(".naomi-");
    if (name.starts_with('.') && tmp != std::string::npos && tmp > 0 && name.size() == tmp + 13) return true;
    if (show_all) return false;
    return name == ".git" || (folder && (name == "build" || name.starts_with("build-") || name == ".cache"));
}

bool name_before(const std::string& a, const std::string& b) {
    std::size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (digit(a[i]) && digit(b[j])) {
            while (i < a.size() && a[i] == '0') ++i;
            while (j < b.size() && b[j] == '0') ++j;
            std::size_t ie = i, je = j;
            while (ie < a.size() && digit(a[ie])) ++ie;
            while (je < b.size() && digit(b[je])) ++je;
            if (ie - i != je - j) return ie - i < je - j;
            if (const int c = a.compare(i, ie - i, b, j, je - j)) return c < 0;
            i = ie;
            j = je;
            continue;
        }
        const auto x = static_cast<unsigned char>(lower(a[i++])), y = static_cast<unsigned char>(lower(b[j++]));
        if (x != y) return x < y;
    }
    const bool a_done = i >= a.size(), b_done = j >= b.size();
    if (a_done != b_done) return a_done;
    return a < b;
}

bool list_folder(const std::string& path, bool show_all, std::vector<Entry>& out, std::string& why) {
    out.clear();
    std::error_code ec;
    fs::directory_iterator it(path, ec);
    if (ec) {
        why = ec == std::errc::permission_denied ? "You don't have permission to look inside." : ec.message() + ".";
        return false;
    }
    for (const fs::directory_iterator end; it != end; it.increment(ec)) {
        std::error_code e;
        Entry x{it->path().filename().string(), it->is_directory(e)};
        if (!hidden_entry(x.name, x.folder, show_all)) out.push_back(std::move(x));
        if (ec) break;
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
        return a.folder != b.folder ? a.folder : name_before(a.name, b.name);
    });
    return true;
}

bool is_inside(const std::string& path, const std::string& folder) {
    if (folder.empty() || !path.starts_with(folder)) return false;
    return path.size() == folder.size() || folder == "/" || path[folder.size()] == '/';
}

std::string moved_path(const std::string& path, const std::string& from, const std::string& to) {
    return is_inside(path, from) ? to + path.substr(from.size()) : path;
}

std::vector<std::string> all_files(const std::string& root, bool show_all, bool& cut,
                                   const std::function<bool()>& stop, std::size_t max) {
    cut = false;
    std::vector<std::string> out;
    std::vector<std::string> todo = {""};   // folders, relative, "src/"
    while (!todo.empty()) {
        const std::string folder = std::move(todo.back());
        todo.pop_back();
        std::error_code ec;
        fs::directory_iterator it(fs::path(root) / folder, fs::directory_options::skip_permission_denied, ec);
        for (const fs::directory_iterator end; !ec && it != end; it.increment(ec)) {
            if (stop && stop()) return out;
            std::error_code e;
            const std::string name = it->path().filename().string();
            const bool dir = it->is_directory(e);
            if (hidden_entry(name, dir, show_all)) continue;
            if (dir) {
                if (!it->is_symlink(e)) todo.push_back(folder + name + "/");
            } else if (it->is_regular_file(e)) {
                if (out.size() == max) { cut = true; return out; }
                out.push_back(folder + name);
            }
        }
    }
    return out;
}

// ── The rows ───────────────────────────────────────────────────────────────

void FolderTree::open(const std::string& root) {
    m_root = root;
    m_expanded.clear();
    build();
}

void FolderTree::show_all(bool on) {
    if (m_all == on) return;
    m_all = on;
    build();
}

int FolderTree::find(const std::string& path) const {
    const auto it = std::find_if(m_rows.begin(), m_rows.end(), [&](const Row& r) { return r.path == path; });
    return it == m_rows.end() ? -1 : static_cast<int>(it - m_rows.begin());
}

bool FolderTree::expand(const std::string& path, std::string& why) {
    std::vector<Entry> inside;
    if (!list_folder(path, m_all, inside, why)) return false;
    if (m_expanded.insert(path).second) build();
    return true;
}

void FolderTree::collapse(const std::string& path) {
    if (m_expanded.erase(path)) build();
}

bool FolderTree::reveal(const std::string& path) {
    if (find(path) >= 0) return true;
    if (m_root.empty() || path == m_root || !is_inside(path, m_root)) return false;
    const auto before = m_expanded;
    for (auto up = fs::path(path).parent_path().string(); up != m_root && is_inside(up, m_root);
         up = fs::path(up).parent_path().string())
        m_expanded.insert(up);
    build();
    if (find(path) >= 0) return true;
    m_expanded = before;   // it is left out: don't open folders for nothing
    build();
    return false;
}

void FolderTree::moved(const std::string& from, const std::string& to) {
    std::set<std::string> now;
    for (const auto& p : m_expanded) now.insert(moved_path(p, from, to));
    m_expanded = std::move(now);
}

bool FolderTree::refresh() {
    build();
    std::error_code ec;
    return m_root.empty() || fs::is_directory(m_root, ec);
}

std::vector<std::string> FolderTree::watched() const {
    std::vector<std::string> out;
    if (!m_root.empty()) out.push_back(m_root);
    for (const auto& r : m_rows) if (r.expanded) out.push_back(r.path);
    return out;
}

std::vector<std::string> FolderTree::expanded() const {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& p : m_expanded) if (fs::is_directory(p, ec)) out.push_back(p);
    return out;
}

void FolderTree::set_expanded(const std::vector<std::string>& paths) {
    m_expanded.clear();
    for (const auto& p : paths) if (p != m_root && is_inside(p, m_root)) m_expanded.insert(p);
    build();
}

void FolderTree::build() {
    m_rows.clear();
    m_layout = find_layout(m_root);
    if (!m_root.empty()) add(m_root, 0);
}

void FolderTree::add(const std::string& folder, int depth) {
    std::vector<Entry> inside;
    std::string why;
    list_folder(folder, m_all, inside, why);
    if (depth == 0 && m_layout) {
        const auto rank = [&](const Entry& e) {
            const auto p = m_layout.part(child(folder, e.name));
            return p == Part::None ? 99 : static_cast<int>(p);
        };
        std::stable_sort(inside.begin(), inside.end(), [&](const Entry& a, const Entry& b) { return rank(a) < rank(b); });
    }
    for (const auto& e : inside) {
        const std::string path = child(folder, e.name);
        const bool open = e.folder && m_expanded.contains(path);
        m_rows.push_back({path, e.name, depth, e.folder, open, depth == 0 ? m_layout.part(path) : Part::None});
        if (open) add(path, depth + 1);
    }
}

}  // namespace naomi::core
