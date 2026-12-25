#include "core/Session.hpp"

#include "core/TextFile.hpp"
#include "json.hpp"

#include <algorithm>
#include <filesystem>

namespace fs = std::filesystem;
using nlohmann::json;

namespace naomi::core {

namespace {
// The wrong kind of value is as good as none.
int number(const json& j, const char* key, int fallback, int low, int high) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_number_integer()) return fallback;
    return static_cast<int>(std::clamp<long long>(it->get<long long>(), low, high));
}
bool yes(const json& j, const char* key, bool fallback) {
    const auto it = j.find(key);
    return it == j.end() || !it->is_boolean() ? fallback : it->get<bool>();
}
std::string words(const json& j, const char* key) {
    const auto it = j.find(key);
    return it == j.end() || !it->is_string() ? "" : it->get<std::string>();
}
constexpr int kBig = 1 << 30;
}  // namespace

Session load_session(const std::string& file) {
    Session s;
    TextFile raw;
    std::string why;
    if (!read_text_file(file, raw, why)) return s;
    const json j = json::parse(raw.text, nullptr, false);
    if (!j.is_object()) return s;

    const int active = number(j, "active", -1, -1, kBig);
    if (const auto it = j.find("tabs"); it != j.end() && it->is_array()) {
        int n = 0;
        for (const auto& t : *it) {
            const int at = n++;
            if (!t.is_object()) continue;
            const std::string path = words(t, "path");
            if (path.empty()) continue;
            if (at == active) s.active = static_cast<int>(s.tabs.size());
            s.tabs.push_back({path, number(t, "line", 1, 1, kBig), number(t, "column", 1, 1, kBig), yes(t, "reading", false)});
        }
    }
    s.folder = words(j, "folder");
    s.project = words(j, "project");
    if (const auto it = j.find("expanded"); it != j.end() && it->is_array())
        for (const auto& e : *it) if (e.is_string()) s.expanded.push_back(e.get<std::string>());
    s.tree_shown = yes(j, "tree_shown", s.tree_shown);
    s.tree_blank = yes(j, "tree_blank", s.tree_blank);
    s.tree_width = number(j, "tree_width", s.tree_width, 120, 2000);
    s.preview_shown = yes(j, "preview_shown", s.preview_shown);
    s.preview_share = number(j, "preview_share", s.preview_share, 10, 90);
    s.info_shown = yes(j, "info_shown", s.info_shown);
    s.width      = number(j, "width", s.width, 400, 20000);
    s.height     = number(j, "height", s.height, 300, 20000);
    s.maximized  = yes(j, "maximized", s.maximized);
    s.zoom       = number(j, "zoom", s.zoom, kLeastZoom, kMostZoom);
    return s;
}

bool save_session(const std::string& file, const Session& s, std::string& why) {
    json tabs = json::array();
    for (const auto& t : s.tabs) tabs.push_back({{"path", t.path}, {"line", t.line}, {"column", t.column}, {"reading", t.reading}});
    const json j = {{"tabs", tabs},           {"active", s.active},         {"folder", s.folder},
                    {"project", s.project},   {"tree_blank", s.tree_blank},
                    {"expanded", s.expanded}, {"tree_shown", s.tree_shown}, {"tree_width", s.tree_width},
                    {"preview_shown", s.preview_shown}, {"preview_share", s.preview_share}, {"info_shown", s.info_shown},
                    {"width", s.width},       {"height", s.height},         {"maximized", s.maximized},
                    {"zoom", s.zoom}};
    std::error_code ec;
    fs::create_directories(fs::path(file).parent_path(), ec);   // a failure shows at the write
    Stamp now;
    return write_text_file(file, j.dump(2, ' ', false, json::error_handler_t::replace) + "\n", {}, nullptr, now, why) ==
           Save::Ok;
}

}  // namespace naomi::core
