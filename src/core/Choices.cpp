#include "core/Choices.hpp"

#include <algorithm>
#include <filesystem>

namespace naomi::core::choices {

namespace {
std::string quoted(const std::string& path) { return "“" + std::filesystem::path(path).filename().string() + "”"; }

bool place(Choices& j, Desk& d, const std::string& label, const Files::Id& id, const std::optional<std::string>& to) {
    return j.run(label, {id}, [&] { d.put(id, to); });
}

std::string brief(const std::string& s) {   // it goes in a menu
    std::size_t n = std::min<std::size_t>(s.size(), 24);
    while (n < s.size() && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) ++n;
    return "“" + s.substr(0, n) + (n < s.size() ? "…”" : "”");
}
std::vector<Contents::Id> records(Desk& d, std::vector<FileEdits>&& files) {
    std::vector<Contents::Id> ids;
    for (auto& f : files)
        if (!f.edits.empty()) ids.push_back(d.contents.edits(f.path, f.text, std::move(f.edits)));
    return ids;
}
}  // namespace

bool palette(Choices& j, Desk& d, const std::string& id, const std::string& title) {
    return j.run("Palette “" + title + "”", {kPalette}, [&] { d.put(kPalette, id); });
}

bool font(Choices& j, Desk& d, const std::optional<std::string>& name) {
    return j.run(name ? "Font “" + *name + "”" : "Standard Font", {kFont}, [&] { d.put(kFont, name); });
}

bool show_all(Choices& j, Desk& d, bool on) {
    return j.run(on ? "Show Build Folders" : "Hide Build Folders", {kShowAll},
                 [&] { d.put(kShowAll, on ? std::optional<std::string>("yes") : std::nullopt); });
}

bool check_typing(Choices& j, Desk& d, bool on) {
    return j.run(on ? "Mark Errors While Typing" : "Don't Mark Errors While Typing", {kCheckTyping},
                 [&] { d.put(kCheckTyping, on ? std::nullopt : std::optional<std::string>("no")); });
}

bool offer_typing(Choices& j, Desk& d, bool on) {
    return j.run(on ? "Suggest Names While Typing" : "Don't Suggest Names While Typing", {kOfferTyping},
                 [&] { d.put(kOfferTyping, on ? std::nullopt : std::optional<std::string>("no")); });
}

bool format_on_save(Choices& j, Desk& d, const Formatter& f, bool on) {
    return j.run(std::string(on ? "Format" : "Don't Format") + " on Save: " + f.title, {on_save_key(f)}, [&] {
        d.put(on_save_key(f), on == f.on_save ? std::nullopt : std::optional<std::string>(on ? "yes" : "no"));
    });
}

bool language(Choices& j, Desk& d, const std::string& file, const std::optional<std::string>& id, const std::string& title) {
    const auto key = Languages::id_of(file);
    return j.run(id ? "Language “" + title + "”" : "Language by Name", {key}, [&] { d.put(key, id); });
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

bool replace(Choices& j, Desk& d, const std::string& what, const std::string& with, std::vector<FileEdits> files) {
    const auto ids = records(d, std::move(files));
    const std::string label = "Replace " + brief(what) + (with.empty() ? " with nothing" : " with " + brief(with)) + " in " +
                              std::to_string(ids.size()) + (ids.size() == 1 ? " File" : " Files");
    return j.run(label, ids, [&] { for (const auto& id : ids) d.put(id, Contents::kReplaced); });
}

bool rename_symbol(Choices& j, Desk& d, const std::string& was, const std::string& now, std::vector<FileEdits> files) {
    const auto ids = records(d, std::move(files));
    const std::string label = "Rename " + brief(was) + " to " + brief(now) + " in " + std::to_string(ids.size()) + (ids.size() == 1 ? " File" : " Files");
    return j.run(label, ids, [&] {
        for (const auto& id : ids) {
            d.put(id, Contents::kReplaced);
            if (d.get(id) == Contents::kReplaced) continue;
            // Half a rename doesn't compile: back with those that were done.
            for (const auto& done : ids) d.put(done, Contents::kFound);
            return;
        }
    });
}

const std::vector<Verb>& verbs() {
    static const std::vector<Verb> table = {
        {"palette",    [](Choices& j, Desk& d, const std::string&)   { palette(j, d, "harbor", "Harbor"); }},
        {"font",       [](Choices& j, Desk& d, const std::string&)   { font(j, d, "Hack 13"); }},
        {"show-all",   [](Choices& j, Desk& d, const std::string&)   { show_all(j, d, true); }},
        {"check-typing", [](Choices& j, Desk& d, const std::string&) { check_typing(j, d, false); }},
        {"offer-typing", [](Choices& j, Desk& d, const std::string&) { offer_typing(j, d, false); }},
        {"format-on-save", [](Choices& j, Desk& d, const std::string&) { format_on_save(j, d, formatters().front(), false); }},
        {"language",   [](Choices& j, Desk& d, const std::string& f) { language(j, d, f + "/a.txt", "python", "Python"); }},
        {"new-file",   [](Choices& j, Desk& d, const std::string& f) { new_file(j, d, f + "/new.txt"); }},
        {"new-folder", [](Choices& j, Desk& d, const std::string& f) { new_folder(j, d, f + "/new"); }},
        {"rename",     [](Choices& j, Desk& d, const std::string& f) { rename(j, d, f + "/a.txt", f + "/b.txt"); }},
        {"duplicate",  [](Choices& j, Desk& d, const std::string& f) { duplicate(j, d, f + "/a.txt", copy_name(f + "/a.txt")); }},
        {"trash",      [](Choices& j, Desk& d, const std::string& f) { trash(j, d, f + "/a.txt"); }},
        {"replace",    [](Choices& j, Desk& d, const std::string& f) {
            TextFile file;
            std::string why;
            read_text_file(f + "/a.txt", file, why);
            const std::string all = file.text;
            replace(j, d, all, "new", {{f + "/a.txt", stamp_of(all), {{0, all, "new"}}}});
        }},
        {"rename-symbol", [](Choices& j, Desk& d, const std::string& f) {
            TextFile file;
            std::string why;
            read_text_file(f + "/a.txt", file, why);
            const std::string all = file.text;
            rename_symbol(j, d, all, "name", {{f + "/a.txt", stamp_of(all), {{0, all, "name"}}}});
        }},
    };
    return table;
}

}  // namespace naomi::core::choices
