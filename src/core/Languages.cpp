#include "core/Languages.hpp"

#include "core/TextFile.hpp"
#include "core/Workspace.hpp"   // moved_path
#include "json.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>

namespace fs = std::filesystem;
using nlohmann::json;

namespace naomi::core {

std::string Languages::real(const std::string& file) const {
    const auto it = m_saved.find(file);
    return it == m_saved.end() ? file : it->second;
}

std::optional<std::string> Languages::of(const std::string& file) const {
    const std::string name = real(file);
    const auto it = std::find_if(m_all.begin(), m_all.end(), [&](const auto& p) { return p.first == name; });
    return it == m_all.end() ? std::nullopt : std::optional(it->second);
}

void Languages::set(const std::string& file, const std::optional<std::string>& v) {
    const std::string name = real(file);
    std::erase_if(m_all, [&](const auto& p) { return p.first == name; });
    if (v) m_all.emplace_back(name, *v);
}

std::optional<std::string> Languages::get(const Id& id) const { return of(id.substr(id_of("").size())); }

void Languages::put(const Id& id, const std::optional<std::string>& v) {
    if (m_door && !m_door()) ++m_strays;
    const std::string file = id.substr(id_of("").size());
    set(file, v);
    if (m_changed) m_changed(real(file));
}

void Languages::moved(const std::string& from, const std::string& to) {
    if (from.empty() || to.empty() || from == to) return;
    std::erase_if(m_all, [&](const auto& p) { return is_inside(p.first, to) && !is_inside(p.first, from); });   // of something long gone
    for (auto& [file, id] : m_all) file = moved_path(file, from, to);
    for (auto& [tab, path] : m_saved) path = moved_path(path, from, to);
}

void Languages::saved_as(const std::string& file, const std::string& path, bool keep) {
    if (file == path) return;
    const auto chosen = of(file);
    if (file.starts_with('#')) {
        set(file, std::nullopt);
        m_saved[file] = path;
    }
    if (chosen && keep) set(path, chosen);
}

void Languages::load(const std::string& path) {
    m_all.clear();
    TextFile raw;
    std::string why;
    if (!read_text_file(path, raw, why)) return;
    const json j = json::parse(raw.text, nullptr, false);
    if (!j.is_array()) return;
    for (const auto& one : j) {
        if (!one.is_object()) continue;
        const auto file = one.find("path"), id = one.find("language");
        if (file == one.end() || id == one.end() || !file->is_string() || !id->is_string()) continue;
        if (const auto name = file->get<std::string>(); name.starts_with('/')) set(name, id->get<std::string>());
    }
}

bool Languages::save(const std::string& path, std::string& why) const {
    json j = json::array();
    const auto from = m_all.size() > kMost ? m_all.size() - kMost : 0;
    for (std::size_t i = from; i < m_all.size(); ++i)
        if (m_all[i].first.starts_with('/')) j.push_back({{"path", m_all[i].first}, {"language", m_all[i].second}});
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);   // a failure shows at the write
    Stamp now;
    return write_text_file(path, j.dump(2, ' ', false, json::error_handler_t::replace) + "\n", {}, nullptr, now, why) == Save::Ok;
}

std::vector<std::size_t> matching_names(const std::vector<std::pair<std::string, std::string>>& names, const std::string& typed) {
    const auto lower = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    std::string want = lower(typed);
    want.erase(0, want.find_first_not_of(' '));
    while (want.ends_with(' ')) want.pop_back();
    std::array<std::vector<std::size_t>, 4> ranks;
    for (std::size_t i = 0; i < names.size(); ++i) {
        const std::string name = lower(names[i].first), id = lower(names[i].second);
        if (name == want || id == want) ranks[0].push_back(i);
        else if (name.starts_with(want) || id.starts_with(want)) ranks[1].push_back(i);
        else if (name.find(" " + want) != std::string::npos) ranks[2].push_back(i);
        else if (name.find(want) != std::string::npos) ranks[3].push_back(i);
    }
    std::vector<std::size_t> out;
    if (want.empty()) { for (std::size_t i = 0; i < names.size(); ++i) out.push_back(i); return out; }
    for (const auto& r : ranks) out.insert(out.end(), r.begin(), r.end());
    return out;
}

}  // namespace naomi::core
