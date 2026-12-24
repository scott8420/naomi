#include "core/Choices.hpp"

#include <filesystem>

namespace naomi::core::choices {

namespace {
std::string quoted(const std::string& path) { return "“" + std::filesystem::path(path).filename().string() + "”"; }

bool place(Choices& j, Desk& d, const std::string& label, const Files::Id& id, const std::optional<std::string>& to) {
    return j.run(label, {id}, [&] { d.put(id, to); });
}
}  // namespace

bool palette(Choices& j, Desk& d, const std::string& id, const std::string& title) {
    return j.run("Palette “" + title + "”", {kPalette}, [&] { d.put(kPalette, id); });
}

bool show_all(Choices& j, Desk& d, bool on) {
    return j.run(on ? "Show Build Folders" : "Hide Build Folders", {kShowAll},
                 [&] { d.put(kShowAll, on ? std::optional<std::string>("yes") : std::nullopt); });
}

bool new_file(Choices& j, Desk& d, const std::string& path) {
    return place(j, d, "New File " + quoted(path), d.files.new_file(), path);
}
bool new_folder(Choices& j, Desk& d, const std::string& path) {
    return place(j, d, "New Folder " + quoted(path), d.files.new_folder(), path);
}
bool rename(Choices& j, Desk& d, const std::string& from, const std::string& to) {
    return place(j, d, "Rename " + quoted(from), d.files.here(from), to);
}
bool duplicate(Choices& j, Desk& d, const std::string& from, const std::string& to) {
    return place(j, d, "Duplicate " + quoted(from), d.files.copy_of(from), to);
}
bool trash(Choices& j, Desk& d, const std::string& path) {
    return place(j, d, "Move " + quoted(path) + " to Trash", d.files.here(path), std::nullopt);
}

const std::vector<Verb>& verbs() {
    static const std::vector<Verb> table = {
        {"palette",    [](Choices& j, Desk& d, const std::string&)   { palette(j, d, "harbor", "Harbor"); }},
        {"show-all",   [](Choices& j, Desk& d, const std::string&)   { show_all(j, d, true); }},
        {"new-file",   [](Choices& j, Desk& d, const std::string& f) { new_file(j, d, f + "/new.txt"); }},
        {"new-folder", [](Choices& j, Desk& d, const std::string& f) { new_folder(j, d, f + "/new"); }},
        {"rename",     [](Choices& j, Desk& d, const std::string& f) { rename(j, d, f + "/a.txt", f + "/b.txt"); }},
        {"duplicate",  [](Choices& j, Desk& d, const std::string& f) { duplicate(j, d, f + "/a.txt", copy_name(f + "/a.txt")); }},
        {"trash",      [](Choices& j, Desk& d, const std::string& f) { trash(j, d, f + "/a.txt"); }},
    };
    return table;
}

}  // namespace naomi::core::choices
