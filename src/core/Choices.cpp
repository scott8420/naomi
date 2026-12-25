#include "core/Choices.hpp"
#include "core/EditorConfig.hpp"   // usual_indent

#include <algorithm>
#include <filesystem>

namespace naomi::core::choices {

namespace {
std::string quoted(const std::string& path) { return "“" + std::filesystem::path(path).filename().string() + "”"; }

bool place(Choices& j, Desk& d, const std::string& label, const Files::Id& id, const std::optional<std::string>& to) {
    return j.run(label, {id}, [&] { d.put(id, to); });
}

// Yours, or the project's if one is open.
bool choose(Choices& j, Desk& d, const std::string& label, const std::string& id, const std::optional<std::string>& to) {
    const auto key = d.settings.key(id);
    return j.run(label, {key}, [&] { d.put(key, d.settings.picture(id, to)); });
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
    return choose(j, d, "Palette “" + title + "”", kPalette, id);
}

bool font(Choices& j, Desk& d, const std::optional<std::string>& name) {
    return choose(j, d, name ? "Font “" + *name + "”" : "Standard Font", kFont, name);
}

bool show_all(Choices& j, Desk& d, bool on) {
    return choose(j, d, on ? "Show Build Folders" : "Hide Build Folders", kShowAll, on ? std::optional<std::string>("yes") : std::nullopt);
}

bool wrap(Choices& j, Desk& d, bool on) {
    return choose(j, d, on ? "Wrap Long Lines" : "Don't Wrap Long Lines", kWrap, on ? std::nullopt : std::optional<std::string>("no"));
}

bool check_typing(Choices& j, Desk& d, bool on) {
    return choose(j, d, on ? "Mark Errors While Typing" : "Don't Mark Errors While Typing", kCheckTyping,
                  on ? std::nullopt : std::optional<std::string>("no"));
}

bool offer_typing(Choices& j, Desk& d, bool on) {
    return choose(j, d, on ? "Suggest Names While Typing" : "Don't Suggest Names While Typing", kOfferTyping,
                  on ? std::nullopt : std::optional<std::string>("no"));
}

bool indent(Choices& j, Desk& d, const std::optional<std::string>& how) {
    const auto i = usual_indent(how);
    return choose(j, d, "Indent with " + indent_name(i), kIndent, how);
}

bool build_line(Choices& j, Desk& d, const std::string& line) {
    if (!d.settings.has_own()) return false;
    return choose(j, d, line.empty() ? "Build with build.sh" : "Build with " + brief(line), kBuild, line.empty() ? std::nullopt : std::optional(line));
}

bool format_on_save(Choices& j, Desk& d, const Formatter& f, bool on) {
    return choose(j, d, std::string(on ? "Format" : "Don't Format") + " on Save: " + f.title, on_save_key(f),
                  on == f.on_save ? std::nullopt : std::optional<std::string>(on ? "yes" : "no"));
}

bool language(Choices& j, Desk& d, const std::string& file, const std::optional<std::string>& id, const std::string& title) {
    const auto key = Languages::id_of(file);
    return j.run(id ? "Language “" + title + "”" : "Language by Name", {key}, [&] { d.put(key, id); });
}

bool breakpoint(Choices& j, Desk& d, const std::string& path, int line) {
    const std::string where = quoted(path) + " " + std::to_string(line);
    std::vector<DebugPlan::Id> there;
    for (const int id : d.plan.at(path, line)) there.push_back(DebugPlan::stop_id(id));
    if (!there.empty()) return j.run("Remove Breakpoint in " + where, there, [&] { for (const auto& id : there) d.put(id, std::nullopt); });
    const auto id = DebugPlan::stop_id(d.plan.new_stop());
    return j.run("Breakpoint in " + where, {id}, [&] { d.put(id, DebugPlan::stop_value(path, line)); });
}

bool no_breakpoints(Choices& j, Desk& d) {
    std::vector<DebugPlan::Id> all;
    for (const auto& [id, s] : d.plan.stops()) all.push_back(DebugPlan::stop_id(id));
    return j.run("Remove All Breakpoints", all, [&] { for (const auto& id : all) d.put(id, std::nullopt); });
}

bool run_line(Choices& j, Desk& d, const std::string& folder, const std::string& line) {
    const auto id = DebugPlan::run_id(folder);
    return j.run("Debug " + brief(line), {id}, [&] { d.put(id, line.empty() ? std::nullopt : std::optional(line)); });
}

bool watch(Choices& j, Desk& d, const std::string& folder, const std::string& what) {
    const auto id = DebugPlan::watch_id(folder);
    const auto had = d.plan.watches(folder);
    if (what.empty() || what.find('\n') != std::string::npos || std::find(had.begin(), had.end(), what) != had.end()) return false;
    return j.run("Watch " + brief(what), {id}, [&] { d.put(id, had.empty() ? what : d.get(id).value_or("") + "\n" + what); });
}

bool unwatch(Choices& j, Desk& d, const std::string& folder, const std::string& what) {
    const auto id = DebugPlan::watch_id(folder);
    std::string left;
    for (const auto& w : d.plan.watches(folder)) if (w != what) left += (left.empty() ? "" : "\n") + w;
    return j.run("Don't Watch " + brief(what), {id}, [&] { d.put(id, left.empty() ? std::nullopt : std::optional(left)); });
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
        {"wrap",       [](Choices& j, Desk& d, const std::string&)   { wrap(j, d, false); }},
        {"check-typing", [](Choices& j, Desk& d, const std::string&) { check_typing(j, d, false); }},
        {"offer-typing", [](Choices& j, Desk& d, const std::string&) { offer_typing(j, d, false); }},
        {"indent",     [](Choices& j, Desk& d, const std::string&)   { indent(j, d, "2"); }},
        {"build-line", [](Choices& j, Desk& d, const std::string&)   { build_line(j, d, "make -j4"); }, true},
        {"format-on-save", [](Choices& j, Desk& d, const std::string&) { format_on_save(j, d, formatters().front(), false); }},
        {"language",   [](Choices& j, Desk& d, const std::string& f) { language(j, d, f + "/a.txt", "python", "Python"); }},
        {"breakpoint", [](Choices& j, Desk& d, const std::string& f) { breakpoint(j, d, f + "/a.txt", 1); }},
        {"run-line",   [](Choices& j, Desk& d, const std::string& f) { run_line(j, d, f, "./a.out"); }},
        {"watch",      [](Choices& j, Desk& d, const std::string& f) { watch(j, d, f, "argc + 1"); }},
        {"unwatch",    [](Choices& j, Desk& d, const std::string& f) { unwatch(j, d, f, "old"); }},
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
