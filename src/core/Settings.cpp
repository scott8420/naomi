#include "core/Settings.hpp"

#include "core/TextFile.hpp"
#include "json.hpp"

#include <filesystem>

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

std::optional<std::string> Settings::get(const Id& id) const {
    const auto it = m_values.find(id);
    return it == m_values.end() ? std::nullopt : std::optional(it->second);
}

void Settings::put(const Id& id, const std::optional<std::string>& v) {
    if (m_door && !m_door()) ++m_strays;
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
        if (const auto v = get(id)) j[id] = *v;
        else j.erase(id);
    }
    std::error_code ec;
    fs::create_directories(fs::path(file).parent_path(), ec);   // a failure shows at the write
    Stamp now;
    const auto text = j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
    return write_text_file(file, text, raw.format, &raw.stamp, now, why) == Save::Ok;
}

namespace choices {

bool palette(Choices& j, Settings& s, const std::string& id, const std::string& title) {
    return j.run("Palette “" + title + "”", {kPalette}, [&] { s.put(kPalette, id); });
}

const std::vector<Verb>& verbs() {
    static const std::vector<Verb> table = {
        {"palette", [](Choices& j, Settings& s) { palette(j, s, "harbor", "Harbor"); }},
    };
    return table;
}

}  // namespace choices
}  // namespace naomi::core
