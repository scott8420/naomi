#pragma once
#include "core/Files.hpp"
#include "core/Settings.hpp"
#include "core/Undo.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Choices -- everything the app does that isn't typing, behind one undo
// journal: settings (the palette) and files (new, rename, duplicate, Trash).
// One Ctrl+Z walks back through both, in the order they happened.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

// The journal's store: hands each record to the one that keeps it.
class Desk {
public:
    using Id    = std::string;
    using Value = std::string;
    Desk(Settings& s, Files& f) : settings(s), files(f) {}

    std::optional<std::string> get(const Id& id) const { return Files::is_id(id) ? files.get(id) : settings.get(id); }
    void put(const Id& id, const std::optional<std::string>& v) {
        if (Files::is_id(id)) files.put(id, v);
        else settings.put(id, v);
    }

    Settings& settings;
    Files&    files;
};

using Choices = Journal<Desk>;

// ── the verbs: every choice the app offers ─────────────────────────────────
// Each is true if a step was kept. A file verb that is false says why in
// Files::trouble().
namespace choices {
inline constexpr const char* kPalette = "palette";
inline constexpr const char* kShowAll = "show_all";   // "yes": the tree shows build and .git too

bool palette(Choices& j, Desk& d, const std::string& id, const std::string& title);
bool show_all(Choices& j, Desk& d, bool on);
bool new_file(Choices& j, Desk& d, const std::string& path);
bool new_folder(Choices& j, Desk& d, const std::string& path);
bool rename(Choices& j, Desk& d, const std::string& from, const std::string& to);
bool duplicate(Choices& j, Desk& d, const std::string& from, const std::string& to);
bool trash(Choices& j, Desk& d, const std::string& path);

// The selftest walks this, in a folder that holds "a.txt". A new verb goes in
// with the button that calls it.
struct Verb {
    std::string name;
    std::function<void(Choices&, Desk&, const std::string& folder)> run;
};
const std::vector<Verb>& verbs();
}  // namespace choices

}  // namespace naomi::core
