#include "core/DebugPlan.hpp"

#include "core/TextFile.hpp"
#include "core/Workspace.hpp"   // moved_path
#include "json.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>

#include <elf.h>
#include <unistd.h>

namespace fs = std::filesystem;
using nlohmann::json;

namespace naomi::core {

namespace {
constexpr int kMostLine = 1 << 30;

int id_in(const std::string& id) { return std::atoi(id.c_str() + std::strlen("stop:")); }
}  // namespace

// ── The store ──────────────────────────────────────────────────────────────

std::optional<std::string> DebugPlan::get(const Id& id) const {
    if (id.starts_with("run:")) {
        const auto it = m_runs.find(id.substr(4));
        return it == m_runs.end() ? std::nullopt : std::optional(it->second);
    }
    if (id.starts_with("watch:")) {
        const auto it = m_watches.find(id.substr(6));
        return it == m_watches.end() ? std::nullopt : std::optional(it->second);
    }
    const auto it = m_stops.find(id_in(id));
    return it == m_stops.end() ? std::nullopt : std::optional(stop_value(it->second.path, it->second.line));
}

void DebugPlan::put(const Id& id, const std::optional<std::string>& v) {
    if (m_door && !m_door()) ++m_strays;
    std::string path;
    if (id.starts_with("run:")) {
        if (v) m_runs[id.substr(4)] = *v;
        else m_runs.erase(id.substr(4));
    } else if (id.starts_with("watch:")) {
        if (v) m_watches[id.substr(6)] = *v;
        else m_watches.erase(id.substr(6));
    } else {
        const int n = id_in(id);
        if (const auto it = m_stops.find(n); it != m_stops.end()) path = it->second.path;
        if (v) {
            Stop s{n, "", 1};
            const auto space = v->find(' ');
            if (space == std::string::npos) return;
            std::from_chars(v->data(), v->data() + space, s.line);
            s.path = path = v->substr(space + 1);
            m_stops[n] = s;
        } else m_stops.erase(n);
    }
    if (m_changed) m_changed(id, path);
}

std::vector<DebugPlan::Stop> DebugPlan::of(const std::string& path) const {
    std::vector<Stop> out;
    for (const auto& [id, s] : m_stops) if (s.path == path) out.push_back(s);
    std::stable_sort(out.begin(), out.end(), [](const Stop& a, const Stop& b) { return a.line < b.line; });
    return out;
}

std::vector<int> DebugPlan::at(const std::string& path, int line) const {
    std::vector<int> out;
    for (const auto& [id, s] : m_stops) if (s.path == path && s.line == line) out.push_back(id);
    return out;
}

std::vector<std::string> DebugPlan::watches(const std::string& folder) const {
    std::vector<std::string> out;
    std::istringstream all(get(watch_id(folder)).value_or(""));
    for (std::string one; std::getline(all, one);) if (!one.empty()) out.push_back(one);
    return out;
}

bool DebugPlan::settle(int id, int line) {
    const auto it = m_stops.find(id);
    if (it == m_stops.end() || it->second.line == line || line < 1) return false;
    it->second.line = line;
    return true;
}

void DebugPlan::moved(const std::string& from, const std::string& to) {
    if (from.empty() || to.empty() || from == to) return;
    std::erase_if(m_stops, [&](const auto& s) { return is_inside(s.second.path, to) && !is_inside(s.second.path, from); });   // of something long gone
    for (auto& [id, s] : m_stops) s.path = moved_path(s.path, from, to);
}

void DebugPlan::load(const std::string& file) {
    m_stops.clear();
    m_runs.clear();
    m_watches.clear();
    TextFile raw;
    std::string why;
    if (!read_text_file(file, raw, why)) return;
    const json j = json::parse(raw.text, nullptr, false);
    if (!j.is_object()) return;
    if (const auto stops = j.find("stops"); stops != j.end() && stops->is_array())
        for (const auto& s : *stops) {
            if (!s.is_object()) continue;
            const auto path = s.find("path"), line = s.find("line");
            if (path == s.end() || line == s.end() || !path->is_string() || !line->is_number_integer()) continue;
            const auto name = path->get<std::string>();
            const auto n = line->get<long long>();
            if (!name.starts_with('/') || n < 1 || n > kMostLine) continue;
            const int id = new_stop();
            m_stops[id] = {id, name, static_cast<int>(n)};
        }
    if (const auto runs = j.find("programs"); runs != j.end() && runs->is_object())
        for (const auto& [folder, line] : runs->items()) if (line.is_string()) m_runs[folder] = line.get<std::string>();
    if (const auto all = j.find("watches"); all != j.end() && all->is_object())
        for (const auto& [folder, list] : all->items()) {
            std::string lines;
            for (const auto& w : list)
                if (list.is_array() && w.is_string() && !w.get<std::string>().empty()) lines += (lines.empty() ? "" : "\n") + w.get<std::string>();
            if (!lines.empty()) m_watches[folder] = lines;
        }
}

bool DebugPlan::save(const std::string& file, std::string& why) const {
    json stops = json::array(), runs = json::object(), watched = json::object();
    for (const auto& [id, s] : m_stops) stops.push_back({{"path", s.path}, {"line", s.line}});
    for (const auto& [folder, line] : m_runs) runs[folder] = line;
    for (const auto& [folder, _] : m_watches) watched[folder] = watches(folder);
    std::error_code ec;
    fs::create_directories(fs::path(file).parent_path(), ec);   // a failure shows at the write
    Stamp now;
    return write_text_file(file, json{{"stops", stops}, {"programs", runs}, {"watches", watched}}.dump(2, ' ', false, json::error_handler_t::replace) + "\n", {}, nullptr, now, why) == Save::Ok;
}

// ── The line ───────────────────────────────────────────────────────────────

RunLine parse_run_line(const std::string& line, const std::string& home) {
    RunLine out;
    std::string word;
    bool any = false, quoted = false;        // is there a word, and was it quoted before any "="
    std::size_t eq = std::string::npos;      // of NAME=value
    const auto done = [&] {
        if (!any) return;
        const bool name = eq != std::string::npos && eq > 0 && !std::isdigit(static_cast<unsigned char>(word[0])) &&
                          std::all_of(word.begin(), word.begin() + static_cast<std::ptrdiff_t>(eq), [](unsigned char c) { return std::isalnum(c) || c == '_'; });
        if (name && out.args.empty()) out.env.emplace_back(word.substr(0, eq), word.substr(eq + 1));
        else out.args.push_back(word);
        word.clear();
        any = quoted = false;
        eq = std::string::npos;
    };
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == ' ' || c == '\t' || c == '\n') { done(); continue; }
        if (c == '\'' || c == '"') {
            if (eq == std::string::npos) quoted = true;
            any = true;
            for (++i;; ++i) {
                if (i >= line.size()) { out.why = std::string("The ") + c + " isn't closed"; return out; }
                if (line[i] == c) break;
                if (c == '"' && line[i] == '\\' && i + 1 < line.size() && std::strchr("\"\\$`", line[i + 1])) ++i;
                word += line[i];
            }
            continue;
        }
        const bool start = !any || (out.args.empty() && eq != std::string::npos && word.size() == eq + 1);
        any = true;
        if (c == '\\' && i + 1 < line.size()) { word += line[++i]; if (eq == std::string::npos) quoted = true; continue; }
        if (c == '~' && start && !home.empty() && (i + 1 == line.size() || std::strchr("/ \t\n", line[i + 1]))) { word += home; continue; }
        if (c == '=' && eq == std::string::npos && !quoted) eq = word.size();
        word += c;
    }
    done();
    if (out.args.empty()) out.why = "No program is named";
    return out;
}

std::string quoted_word(const std::string& word) {
    if (!word.empty() && word.find_first_of(" \t\n'\"\\$`=~;&|<>()*?[]{}#!") == std::string::npos) return word;
    std::string out = "'";
    for (const char c : word) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

// ── The file ───────────────────────────────────────────────────────────────

Built look_at_program(const std::string& path) {
    Built b;
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return b;
    std::ifstream in(path, std::ios::binary);
    const auto at = [&](std::uint64_t from, void* to, std::size_t n) {
        in.clear();
        in.seekg(static_cast<std::streamoff>(from));
        in.read(static_cast<char*>(to), static_cast<std::streamsize>(n));
        return in.gcount() == static_cast<std::streamsize>(n);
    };
    std::array<unsigned char, EI_NIDENT> magic{};
    const bool elf = at(0, magic.data(), magic.size()) && std::memcmp(magic.data(), ELFMAG, SELFMAG) == 0;
    b.kind = ::access(path.c_str(), X_OK) != 0 ? Built::Kind::NotAllowed : elf ? Built::Kind::Program : Built::Kind::Script;
    if (!elf) return b;
    b.lines = true;                          // of one we can't look into, no harm is said
    Elf64_Ehdr head{};
    if (magic[EI_CLASS] != ELFCLASS64 || magic[EI_DATA] != ELFDATA2LSB || !at(0, &head, sizeof head)) return b;
    if (head.e_type == ET_REL || head.e_type == ET_CORE) { b.library = true; return b; }
    bool loader = head.e_type == ET_EXEC;
    for (int i = 0; i < head.e_phnum && !loader; ++i) {
        Elf64_Phdr p{};
        if (!at(head.e_phoff + static_cast<std::uint64_t>(i) * sizeof p, &p, sizeof p)) break;
        loader = p.p_type == PT_INTERP;
    }
    b.library = !loader;
    Elf64_Shdr names{};
    if (head.e_shentsize != sizeof(Elf64_Shdr) || !at(head.e_shoff + std::uint64_t{head.e_shstrndx} * sizeof names, &names, sizeof names)) return b;
    std::string text(static_cast<std::size_t>(std::min<std::uint64_t>(names.sh_size, 1u << 20)), '\0');
    if (!at(names.sh_offset, text.data(), text.size())) return b;
    // Or in a file of its own, as a distribution does it.
    b.lines = false;
    for (const char* section : {".debug_info", ".zdebug_info", ".gnu_debuglink"}) b.lines = b.lines || text.find(section) != std::string::npos;
    return b;
}

std::vector<std::string> built_programs(const std::string& folder) {
    struct Found { std::string typed; bool same, test; fs::file_time_type at; };
    std::vector<Found> all;
    if (folder.empty()) return {};
    const fs::path root(folder);
    const auto low = [](std::string s) { for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; };
    const std::string project = low(root.filename().string());
    int left = 20000;                        // entries: a home folder isn't a project
    const std::function<void(const fs::path&, int)> look = [&](const fs::path& in, int deep) {
        std::error_code ec;
        for (fs::directory_iterator it(in, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end && left > 0; it.increment(ec), --left) {
            const auto name = it->path().filename().string();
            std::error_code e;
            if (it->is_directory(e)) {
                if (deep > 0 && !it->is_symlink(e) && name != "CMakeFiles" && !name.starts_with('.') && name != "node_modules") look(it->path(), deep - 1);
                continue;
            }
            if (!it->is_regular_file(e) || name.find(".so") != std::string::npos || ::access(it->path().c_str(), X_OK) != 0) continue;
            const auto b = look_at_program(it->path().string());
            if (b.kind != Built::Kind::Program || b.library) continue;
            all.push_back({"./" + quoted_word(it->path().lexically_relative(root).string()), low(name) == project, low(name).find("test") != std::string::npos, it->last_write_time(e)});
        }
    };
    look(root, 0);
    std::error_code ec;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const auto name = it->path().filename().string();
        std::error_code e;
        if (it->is_directory(e) && (name == "build" || name.starts_with("build-") || name == "builddir" || name == "bin" || name == "target" || name == "out" || name == "src" || name == "zig-out")) look(it->path(), 2);
    }
    std::sort(all.begin(), all.end(), [](const Found& a, const Found& b) {
        if (a.same != b.same) return a.same;
        if (a.test != b.test) return b.test;
        if (a.at != b.at) return a.at > b.at;
        return a.typed < b.typed;
    });
    std::vector<std::string> out;
    for (const auto& f : all) if (out.size() < 30) out.push_back(f.typed);
    return out;
}

bool can_stop_in(const std::string& language) {
    static constexpr std::array<std::string_view, 12> known = {"c", "cpp", "chdr", "cpphdr", "objc", "rust", "go", "fortran", "ada", "d", "pascal", "vala"};
    return std::find(known.begin(), known.end(), language) != known.end();
}

}  // namespace naomi::core
