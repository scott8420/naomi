#include "core/ProjectFile.hpp"

#include "core/TextFile.hpp"
#include "core/Workspace.hpp"   // is_inside
#include "json.hpp"

#include <algorithm>
#include <filesystem>

namespace fs = std::filesystem;
using json = nlohmann::ordered_json;   // the folder first, as a reader wants it

namespace naomi::core {

namespace {
constexpr int kBig = 1 << 30;

// `path` as seen from `base`, if it is in there.
std::string from(const std::string& base, const std::string& path) {
    if (path == base) return ".";
    return is_inside(path, base) ? fs::path(path).lexically_relative(base).string() : path;
}
std::string whole(const std::string& base, const std::string& path) {
    auto p = (fs::path(base) / path).lexically_normal().string();   // a whole path stays what it is
    if (p.size() > 1 && p.back() == '/') p.pop_back();
    return p;
}
std::string home_of(const std::string& file) { return fs::path(file).parent_path().string(); }

int number(const json& j, const char* key, int fallback, int low) {
    const auto it = j.find(key);
    return it == j.end() || !it->is_number_integer() ? fallback : static_cast<int>(std::clamp<long long>(it->get<long long>(), low, kBig));
}
std::string words(const json& j, const char* key) {
    const auto it = j.find(key);
    return it == j.end() || !it->is_string() ? "" : it->get<std::string>();
}

bool read(const std::string& file, json& j, TextFile& raw, std::string& why) {
    if (!read_text_file(file, raw, why)) return false;
    j = json::parse(raw.text, nullptr, false);
    if (j.is_object()) return true;
    why = "It is not valid JSON.";
    return false;
}

bool write(const std::string& file, json j, const TextFile& raw, const ProjectFile& p, const std::set<std::string>& chosen, std::string& why) {
    std::error_code ec;
    if (const auto was = words(j, "folder"); was.empty() || !fs::is_directory(whole(home_of(file), was), ec)) j["folder"] = from(home_of(file), p.folder);

    json& settings = j["settings"];
    if (!settings.is_object()) settings = json::object();
    for (const auto& id : chosen) {
        const auto it = p.settings.find(id);
        if (it == p.settings.end()) settings.erase(id);
        else settings[id] = it->second ? json(*it->second) : json(nullptr);
    }
    json tabs = json::array(), expanded = json::array();
    for (const auto& t : p.tabs) {
        json one = {{"path", from(p.folder, t.path)}, {"line", t.line}, {"column", t.column}};
        if (t.reading) one["reading"] = true;
        tabs.push_back(std::move(one));
    }
    for (const auto& e : p.expanded) expanded.push_back(from(p.folder, e));
    j["tabs"] = std::move(tabs);
    j["active"] = p.active;
    j["expanded"] = std::move(expanded);

    const auto text = j.dump(2, ' ', false, json::error_handler_t::replace) + "\n";
    if (raw.stamp.exists && text == raw.text) return true;
    Stamp now;
    return write_text_file(file, text, raw.format, &raw.stamp, now, why) == Save::Ok;
}
}  // namespace

bool is_project_file(const std::string& path) {
    const auto name = fs::path(path).filename().string();
    return name.size() > std::string(kProjectEnding).size() && name.ends_with(kProjectEnding);
}

std::string project_title(const std::string& file) { return fs::path(file).stem().string(); }

std::string project_file_name(const std::string& folder) {
    auto name = fs::path(folder).filename().string();
    if (const std::string tail = "-project"; name.size() > tail.size() && name.ends_with(tail)) name.resize(name.size() - tail.size());
    return (name.empty() ? "project" : name) + kProjectEnding;
}

std::string with_project_ending(const std::string& path) { return is_project_file(path) ? path : path + kProjectEnding; }

bool load_project_file(const std::string& file, ProjectFile& out, std::string& why) {
    json j;
    TextFile raw;
    if (!read(file, j, raw, why)) return false;
    ProjectFile p;
    p.folder = words(j, "folder");
    if (p.folder.empty()) { why = "It doesn't say which folder it is about: \"folder\" is missing."; return false; }
    p.folder = whole(home_of(file), p.folder);

    if (const auto it = j.find("settings"); it != j.end() && it->is_object())
        for (const auto& [id, v] : it->items()) {
            if (v.is_string()) p.settings[id] = v.get<std::string>();
            else if (v.is_null()) p.settings[id] = std::nullopt;
        }
    const int active = number(j, "active", -1, -1);
    if (const auto it = j.find("tabs"); it != j.end() && it->is_array()) {
        int n = 0;
        for (const auto& t : *it) {
            const int at = n++;
            if (!t.is_object()) continue;
            const auto path = words(t, "path");
            if (path.empty()) continue;
            if (at == active) p.active = static_cast<int>(p.tabs.size());
            const auto reading = t.find("reading");
            p.tabs.push_back({whole(p.folder, path), number(t, "line", 1, 1), number(t, "column", 1, 1),
                              reading != t.end() && reading->is_boolean() && reading->get<bool>()});
        }
    }
    if (const auto it = j.find("expanded"); it != j.end() && it->is_array())
        for (const auto& e : *it) if (e.is_string()) p.expanded.push_back(whole(p.folder, e.get<std::string>()));
    out = std::move(p);
    return true;
}

bool save_project_file(const std::string& file, const ProjectFile& p, const std::set<std::string>& chosen, std::string& why) {
    std::error_code ec;
    if (fs::symlink_status(file, ec).type() == fs::file_type::not_found) return make_project_file(file, p, why);
    json j;
    TextFile raw;
    if (read(file, j, raw, why)) return write(file, std::move(j), raw, p, chosen, why);
    why += " It was left as it is.";
    return false;
}

bool make_project_file(const std::string& file, const ProjectFile& p, std::string& why) {
    std::set<std::string> all;
    for (const auto& [id, _] : p.settings) all.insert(id);
    TextFile raw;
    std::error_code ec;
    if (fs::exists(file, ec)) {   // the one who asked was asked about that
        std::string bytes;
        if (!read_bytes(file, bytes, kMaxFileBytes, why)) return false;
        raw.stamp = stamp_of(bytes);
    }
    return write(file, json::object(), raw, p, all, why);
}

}  // namespace naomi::core
