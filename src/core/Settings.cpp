#include "core/Settings.hpp"

#include "core/TextFile.hpp"
#include "json.hpp"

#include <filesystem>
#include <string_view>

namespace fs = std::filesystem;

namespace naomi::core {

namespace {
// Missing is fine (an empty object); there but not readable as settings is not.
bool read(const std::string& file, nlohmann::json& j, TextFile& raw, std::string& why) {
    j = nlohmann::json::object();
    raw = {};
    std::error_code ec;
    if (fs::symlink_status(file, ec).type() == fs::file_type::not_found) return true;
    if (!read_text_file(file, raw, why)) return false;
    if (raw.text.find_first_not_of(" \t\r\n") == std::string::npos) return true;
    j = nlohmann::json::parse(raw.text, nullptr, false);
    if (j.is_object()) return true;
    why = file + " is not valid JSON, so it was left alone.";
    return false;
}
}  // namespace

namespace {
constexpr std::string_view kOwn = "own:";
// A project's record as one word: "=harbor", or "-" for the standard.
std::string as_word(const std::optional<std::string>& v) { return v ? "=" + *v : "-"; }
}  // namespace

std::optional<std::string> Settings::get(const Id& id) const {
    if (id.starts_with(kOwn)) {
        const auto it = own().find(id.substr(kOwn.size()));
        return it == own().end() ? std::nullopt : std::optional(as_word(it->second));
    }
    if (const auto it = own().find(id); it != own().end()) return it->second;
    const auto it = m_values.find(id);
    return it == m_values.end() ? std::nullopt : std::optional(it->second);
}

std::optional<Settings::Value> Settings::picture(const Id& id, const std::optional<std::string>& v) const {
    if (!m_own) return v;
    const auto yours = m_values.find(id);
    const bool same = yours == m_values.end() ? !v : v == yours->second;
    return same ? std::nullopt : std::optional(as_word(v));
}

void Settings::put(const Id& id, const std::optional<std::string>& v) {
    if (m_door && !m_door()) ++m_strays;
    if (id.starts_with(kOwn)) {
        if (!m_own) return;   // its project is shut
        const Id plain = id.substr(kOwn.size());
        if (!v) m_own->erase(plain);
        else (*m_own)[plain] = v->starts_with('=') ? std::optional(v->substr(1)) : std::nullopt;
        m_own_chosen.insert(plain);
        if (m_changed) m_changed(plain);
        return;
    }
    if (v) m_values[id] = *v;
    else   m_values.erase(id);
    m_chosen.insert(id);
    if (m_changed) m_changed(id);
}

bool Settings::load(const std::string& file, std::string& why) {
    m_values.clear();
    m_chosen.clear();
    nlohmann::json j;
    TextFile raw;
    if (!read(file, j, raw, why)) return false;
    for (const auto& [key, value] : j.items())
        if (value.is_string()) m_values[key] = value.get<std::string>();
    return true;
}

bool Settings::save(const std::string& file, std::string& why) const {
    nlohmann::json j;
    TextFile raw;
    if (!read(file, j, raw, why)) return false;
    for (const auto& id : m_chosen) {
        if (const auto it = m_values.find(id); it != m_values.end()) j[id] = it->second;   // yours, whatever a project says
        else j.erase(id);
    }
    std::error_code ec;
    fs::create_directories(fs::path(file).parent_path(), ec);   // a failure shows at the write
    Stamp now;
    const auto text = j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
    return write_text_file(file, text, raw.format, &raw.stamp, now, why) == Save::Ok;
}

}  // namespace naomi::core
