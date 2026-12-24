#include "core/Settings.hpp"
#include "selftest.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <unistd.h>

// settings.json, and the choices that go through the undo journal.

namespace core = naomi::core;
namespace fs = std::filesystem;

void test_settings() {
    const std::string root = (fs::temp_directory_path() / ("naomi_selftest_settings_" + std::to_string(::getpid()))).string();
    const std::string file = root + "/naomi/settings.json";
    fs::remove_all(root);
    const auto slurp = [&] {
        std::ifstream f(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f), {});
    };
    const auto spill = [&](const std::string& s) { std::ofstream(file, std::ios::binary) << s; };
    std::string why;

    // THE GATE: every choice is one step, through the door, and comes back.
    for (const auto& v : core::choices::verbs()) {
        core::Settings s;
        core::Choices j{s};
        s.set_door([&] { return j.open(); });
        const auto now = [&] { return s.get(core::choices::kPalette); };
        const auto before = now();
        v.run(j, s);
        const auto after = now();
        check("gate/" + v.name + ": one step, through the door", s.strays() == 0 && j.size() == 1 && before != after);
        j.undo();
        check("gate/" + v.name + ": undo puts it back", now() == before);
        j.redo();
        check("gate/" + v.name + ": redo does it again", now() == after && s.strays() == 0);
        v.run(j, s);
        check("gate/" + v.name + ": the same choice again is no step", j.size() == 1);
    }

    core::Settings s;
    core::Choices j{s};
    check("settings: no file is a first run", s.load(file, why) && !s.get("palette"));
    core::choices::palette(j, s, "morning", "Morning");
    check("choice: the step is named", j.undo_label() == "Palette “Morning”", j.undo_label());
    check("settings: saved, folder and all", s.save(file, why), why);
    core::Settings t;
    check("settings: read back", t.load(file, why) && t.get("palette") == "morning");

    spill("{\n  \"font\": {\"size\": 12},\n  \"palette\": \"dusk\",\n  \"later\": \"x\"\n}\n");
    check("settings: save over a file changed since", s.save(file, why), why);
    check("settings: ours is written, the rest is left alone",
          slurp().find("\"size\": 12") != std::string::npos && slurp().find("\"later\": \"x\"") != std::string::npos &&
          slurp().find("\"palette\": \"morning\"") != std::string::npos);

    j.undo();
    check("settings: undone to nothing, the name goes", s.save(file, why) && slurp().find("palette") == std::string::npos);

    for (const std::string bad : {"{ \"palette\": \"dusk\", ", "[1, 2]", "hello"}) {
        spill(bad);
        why.clear();
        check("settings: not JSON is reported: " + bad, !t.load(file, why) && !why.empty(), why);
        core::choices::palette(j, s, "harbor", "Harbor");
        check("settings: and never written over: " + bad, !s.save(file, why) && slurp() == bad);
        j.undo();
    }
    spill("");
    core::choices::palette(j, s, "harbor", "Harbor");
    check("settings: an empty file is as good as none", s.save(file, why) && t.load(file, why) && t.get("palette") == "harbor");
    fs::remove_all(root);
}
