#include "core/Choices.hpp"
#include "selftest.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

// New, rename, duplicate, Trash and their undo, on real files with a Trash of
// our own. The rule behind every case: nothing is written over, nothing is
// deleted, and what can't be done changes nothing.

namespace core = naomi::core;
namespace choices = naomi::core::choices;
namespace fs = std::filesystem;

namespace {

std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
void spill(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }

// Every name below a folder, with contents.
std::map<std::string, std::string> look(const fs::path& root) {
    std::map<std::string, std::string> out;
    for (const auto& e : fs::recursive_directory_iterator(root))
        out[fs::relative(e.path(), root).string()] = e.is_regular_file() ? slurp(e.path()) : "<folder>";
    return out;
}

// A folder "w" with a.txt in it, a Trash laid out like the desktop's, and the
// whole of what the app has behind Ctrl+Z.
struct Bench {
    fs::path root, w, bin;
    bool trash_works = true;
    core::Settings settings;
    core::Files files;
    core::Contents contents;
    core::Languages languages;
    core::DebugPlan plan;
    core::Desk desk{settings, files, contents, languages, plan};
    core::Choices j{desk};
    std::string log;

    explicit Bench(const fs::path& r)
        : root(r), w(r / "w"), bin(r / "Trash"), files([this](const std::string& p, std::string& where, std::string& why) {
              if (!trash_works) { why = "No Trash here."; return false; }
              struct stat st{};
              ::lstat(p.c_str(), &st);
              std::string name = fs::path(p).filename().string();
              while (fs::exists(fs::symlink_status(bin / "files" / name))) name += ".2";
              spill(bin / "info" / (name + ".trashinfo"), "[Trash Info]\n");
              fs::rename(p, bin / "files" / name);
              where = core::find_in_trash({"/nowhere", (bin / "files").string()}, st.st_dev, st.st_ino);
              return true;
          }) {
        fs::remove_all(root);
        fs::create_directories(w);
        fs::create_directories(bin / "files");
        fs::create_directories(bin / "info");
        spill(w / "a.txt", "the text\n");
        settings.set_door([this] { return j.open(); });
        files.set_door([this] { return j.open(); });
        contents.set_door([this] { return j.open(); });
        languages.set_door([this] { return j.open(); });
        plan.set_door([this] { return j.open(); });
        files.set_on_change([this](const std::string& from, const std::string& to) {
            const auto name = [](const std::string& p) { return p.empty() ? "-" : fs::path(p).filename().string(); };
            log += name(from) + ">" + name(to) + " ";
        });
    }
    std::string at(const std::string& name) const { return (w / name).string(); }
    bool has(const std::string& name) const { return fs::exists(fs::symlink_status(w / name)); }
    std::size_t binned() const {
        return static_cast<std::size_t>(std::distance(fs::directory_iterator(bin / "files"), fs::directory_iterator{}));
    }
};

}  // namespace

void test_files() {
    const fs::path root = fs::temp_directory_path() / ("naomi_selftest_files_" + std::to_string(::getpid()));

    // THE GATE: every choice is one step, through the door, and comes back.
    // Twice: into your own settings, and into an open project's.
    for (const bool in_project : {false, true}) for (const auto& v : choices::verbs()) {
        if (v.only_in_project && !in_project) continue;
        Bench b(root);
        if (in_project) b.settings.open_own({{"palette", "sky"}});
        spill(root / "debug.json", "{\"watches\":{\"" + b.w.string() + "\":[\"old\"]}}");
        b.plan.load((root / "debug.json").string());
        const auto now = [&] {
            auto all = look(b.w);
            for (const auto& w : b.plan.watches(b.w.string())) all["(watches)"] += w + ";";
            all["(palette)"] = b.settings.get(choices::kPalette).value_or("");
            all["(on save)"] = b.settings.get("format_on_save.cpp").value_or("");
            all["(font)"] = b.settings.get(choices::kFont).value_or("");
            all["(wrap)"] = b.settings.get(choices::kWrap).value_or("");
            all["(all)"] = b.settings.get(choices::kShowAll).value_or("");
            all["(typing)"] = b.settings.get(choices::kCheckTyping).value_or("");
            all["(offers)"] = b.settings.get(choices::kOfferTyping).value_or("");
            all["(indent)"] = b.settings.get(choices::kIndent).value_or("");
            all["(build)"] = b.settings.get(choices::kBuild).value_or("");
            all["(breakpoints)"] = b.plan.at(b.at("a.txt"), 1).empty() ? "" : "one";
            all["(run line)"] = b.plan.run_line(b.w.string());
            all["(language)"] = b.languages.of(b.at("a.txt")).value_or("");
            return all;
        };
        const auto before = now();
        v.run(b.j, b.desk, b.w.string());
        const auto after = now();
        check("gate/" + v.name + ": one step, through the door",
              b.settings.strays() + b.files.strays() + b.contents.strays() + b.languages.strays() + b.plan.strays() == 0 && b.j.size() == 1 && before != after);
        for (int i = 0; i < 2; ++i) {
            b.j.undo();
            check("gate/" + v.name + ": undo puts it back", now() == before && b.files.trouble().empty() && b.contents.trouble().empty());
            b.j.redo();
            check("gate/" + v.name + ": redo does it again", now() == after && b.files.trouble().empty() && b.contents.trouble().empty());
        }
        check("gate/" + v.name + ": still no stray write", b.settings.strays() + b.files.strays() + b.contents.strays() + b.languages.strays() == 0);
    }
    {
        Bench b(root);
        choices::palette(b.j, b.desk, "harbor", "Harbor");
        choices::palette(b.j, b.desk, "harbor", "Harbor");
        check("choice: the same palette again is no step", b.j.size() == 1);
        choices::rename(b.j, b.desk, b.at("a.txt"), b.at("b.txt"));
        check("choice: a step is named", b.j.undo_label() == "Rename “a.txt”", b.j.undo_label());
        b.j.undo();
        b.j.undo();
        check("choice: files and settings share one undo", b.has("a.txt") && !b.settings.get(choices::kPalette));
    }
    {   // Never over anything
        Bench b(root);
        spill(b.w / "b.txt", "another\n");
        const auto before = look(b.w);
        check("taken: rename is refused and is no step",
              !choices::rename(b.j, b.desk, b.at("a.txt"), b.at("b.txt")) && b.j.size() == 0 && look(b.w) == before);
        const auto why = b.files.trouble();
        check("taken: and says why", why.find("already") != std::string::npos, why);
        check("taken: said once", b.files.trouble().empty());
        choices::new_file(b.j, b.desk, b.at("b.txt"));
        check("taken: new file", b.j.size() == 0 && look(b.w) == before && !b.files.trouble().empty());
        choices::new_folder(b.j, b.desk, b.at("b.txt"));
        check("taken: new folder", b.j.size() == 0 && look(b.w) == before && !b.files.trouble().empty());
        choices::duplicate(b.j, b.desk, b.at("a.txt"), b.at("b.txt"));
        check("taken: duplicate, and no half copy left", b.j.size() == 0 && look(b.w) == before && !b.files.trouble().empty());
        fs::create_symlink("/nowhere/at/all", b.w / "dangling");
        choices::rename(b.j, b.desk, b.at("a.txt"), b.at("dangling"));
        check("taken: a link that points at nothing is something", b.has("a.txt") && fs::is_symlink(b.w / "dangling"));
        b.files.trouble();
    }
    {   // Undo when the world has moved on
        Bench b(root);
        choices::rename(b.j, b.desk, b.at("a.txt"), b.at("b.txt"));
        spill(b.w / "a.txt", "somebody else's\n");
        b.j.undo();
        check("undo rename: never over a newcomer",
              slurp(b.w / "a.txt") == "somebody else's\n" && slurp(b.w / "b.txt") == "the text\n");
        check("undo rename: says so", !b.files.trouble().empty());
        fs::remove(b.w / "a.txt");
        b.j.redo();   // it is already there: nothing to do
        check("undo rename: can be tried again", b.files.trouble().empty() && b.has("b.txt"));
        b.j.undo();
        check("undo rename: and then works", slurp(b.w / "a.txt") == "the text\n" && !b.has("b.txt") && b.files.trouble().empty());
    }
    {
        Bench b(root);
        choices::trash(b.j, b.desk, b.at("a.txt"));
        check("trash: in the Trash, not gone", !b.has("a.txt") && b.binned() == 1);
        spill(b.w / "a.txt", "newer\n");
        b.j.undo();
        check("undo trash: never over a newcomer", slurp(b.w / "a.txt") == "newer\n" && b.binned() == 1 && !b.files.trouble().empty());
        fs::remove(b.w / "a.txt");
        b.j.redo();
        b.j.undo();
        check("undo trash: back, and its Trash note is gone",
              slurp(b.w / "a.txt") == "the text\n" && b.binned() == 0 && fs::is_empty(b.bin / "info"));
        b.j.redo();
        fs::remove_all(b.bin / "files" / "a.txt");
        b.j.undo();
        const auto why = b.files.trouble();
        check("undo trash: the Trash was emptied, and it says so", !b.has("a.txt") && why.find("not in the Trash") != std::string::npos, why);
    }
    {
        Bench b(root);
        b.trash_works = false;
        check("no Trash: nothing is deleted and it is no step",
              !choices::trash(b.j, b.desk, b.at("a.txt")) && b.has("a.txt") && b.j.size() == 0);
        check("no Trash: says so", b.files.trouble().find("No Trash here") != std::string::npos);
        choices::new_file(b.j, b.desk, b.at("n.txt"));
        spill(b.w / "n.txt", "typed since\n");
        b.j.undo();
        check("no Trash: undoing a new file keeps it", slurp(b.w / "n.txt") == "typed since\n" && !b.files.trouble().empty());
    }
    {
        Bench b(root);
        choices::new_file(b.j, b.desk, b.at("n.txt"));
        spill(b.w / "n.txt", "typed since\n");
        b.j.undo();
        check("undo new: what was typed is in the Trash", !b.has("n.txt") && b.binned() == 1);
        b.j.redo();
        check("redo new: and comes back", slurp(b.w / "n.txt") == "typed since\n");
        check("changes are told in order", b.log == "->n.txt n.txt>- ->n.txt ", b.log);
    }
    {   // Several steps, a folder moving under them
        Bench b(root);
        fs::create_directories(b.w / "src");
        spill(b.w / "src/x.cpp", "x\n");
        choices::rename(b.j, b.desk, b.at("src/x.cpp"), b.at("src/y.cpp"));
        choices::rename(b.j, b.desk, b.at("src"), b.at("lib"));
        choices::rename(b.j, b.desk, b.at("lib/y.cpp"), b.at("lib/z.cpp"));
        choices::trash(b.j, b.desk, b.at("lib"));
        const auto end = look(b.w);
        for (int i = 0; i < 4; ++i) b.j.undo();
        check("a chain: all the way back", slurp(b.w / "src/x.cpp") == "x\n" && !b.has("lib") && b.files.trouble().empty());
        for (int i = 0; i < 4; ++i) b.j.redo();
        check("a chain: and forward", look(b.w) == end && b.files.trouble().empty());
    }
    {   // Duplicate
        Bench b(root);
        fs::permissions(b.w / "a.txt", fs::perms(0750));
        check("duplicate: named", core::copy_name(b.at("a.txt")) == b.at("a (copy).txt"), core::copy_name(b.at("a.txt")));
        choices::duplicate(b.j, b.desk, b.at("a.txt"), core::copy_name(b.at("a.txt")));
        check("duplicate: contents and mode", slurp(b.w / "a (copy).txt") == "the text\n" &&
              fs::status(b.w / "a (copy).txt").permissions() == fs::perms(0750));
        check("duplicate: the next one", core::copy_name(b.at("a.txt")) == b.at("a (copy 2).txt"));
        check("duplicate: a dotfile", core::copy_name(b.at(".bashrc")) == b.at(".bashrc (copy)"), core::copy_name(b.at(".bashrc")));
        const auto before = look(b.w);
        choices::duplicate(b.j, b.desk, b.w.string(), (root / "w2").string());
        check("duplicate: not a folder, and it says so", !fs::exists(root / "w2") && look(b.w) == before && !b.files.trouble().empty());
    }
    {   // Names
        Bench b(root);
        const auto bad = [&](const std::string& n) { return !core::name_trouble(b.w.string(), n).empty(); };
        check("names: refused", bad("") && bad(".") && bad("..") && bad("x/y") && bad("a.txt") && bad(std::string(256, 'x')));
        check("names: fine", !bad("b.txt") && !bad(".hidden") && !bad("two words; rm -rf") && !bad(std::string(255, 'x')));
        check("names: its own name is no clash", core::name_trouble(b.w.string(), "a.txt", "a.txt").empty());
    }
    fs::remove_all(root);
}
