#include "core/Choices.hpp"
#include "selftest.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <unistd.h>

// settings.json. The gate that walks every choice is in test_files.cpp.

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

    core::Settings s;
    core::Files none([](const std::string&, std::string&, std::string&) { return false; });
    core::Contents nothing;
    core::Languages no_languages;
    core::DebugPlan no_plan;
    core::Desk d{s, none, nothing, no_languages, no_plan};
    core::Choices j{d};
    check("settings: no file is a first run", s.load(file, why) && !s.get("palette"));
    core::choices::palette(j, d, "morning", "Morning");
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
        core::choices::palette(j, d, "harbor", "Harbor");
        check("settings: and never written over: " + bad, !s.save(file, why) && slurp() == bad);
        j.undo();
    }
    spill("");
    core::choices::palette(j, d, "harbor", "Harbor");
    check("settings: an empty file is as good as none", s.save(file, why) && t.load(file, why) && t.get("palette") == "harbor");
    fs::remove_all(root);
}
