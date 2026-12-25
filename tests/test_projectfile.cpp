#include "core/Choices.hpp"
#include "core/EditorConfig.hpp"
#include "core/Project.hpp"
#include "core/ProjectFile.hpp"
#include "selftest.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

// name.naomi, and a project's own settings over yours.

namespace core = naomi::core;
namespace choices = naomi::core::choices;
namespace fs = std::filesystem;

namespace {
std::string slurp(const std::string& file) {
    std::ifstream f(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}
void spill(const std::string& file, const std::string& s) { std::ofstream(file, std::ios::binary) << s; }
bool has(const std::string& all, const std::string& part) { return all.find(part) != std::string::npos; }

void test_file(const std::string& root) {
    const std::string dir = root + "/demo-project", file = dir + "/demo.naomi";
    fs::create_directories(dir + "/demo/src");
    std::string why;

    check("project: its name, from the folder's", core::project_file_name("/x/demo-project") == "demo.naomi" &&
          core::project_file_name("/x/demo") == "demo.naomi" && core::project_file_name("/") == "project.naomi" &&
          core::project_file_name("/x/-project") == "-project.naomi");
    check("project: the ending is put on, once", core::with_project_ending("/x/a") == "/x/a.naomi" && core::with_project_ending("/x/a.naomi") == "/x/a.naomi" &&
          core::with_project_ending("/x/a.json") == "/x/a.json.naomi");
    check("project: what is one", core::is_project_file("/x/a.naomi") && !core::is_project_file("/x/.naomi") && !core::is_project_file("/x/a.naomi/b") && !core::is_project_file("/x/a.cpp"));

    core::ProjectFile p;
    p.folder = dir;
    p.settings = {{"palette", "harbor"}, {"font", std::nullopt}};
    p.tabs = {{dir + "/demo/src/a \"b\".cpp", 12, 3, true}, {"/etc/hosts", 1, 1}};
    p.active = 1;
    p.expanded = {dir + "/demo", dir + "/demo/src"};
    core::ProjectFile q;
    check("project: made and read back", core::make_project_file(file, p, why) && core::load_project_file(file, q, why) && q == p, why);
    check("project: the folder and the tabs in it are written from here", has(slurp(file), "\"folder\": \".\"") && has(slurp(file), "\"path\": \"demo/src/a") &&
          has(slurp(file), "\"/etc/hosts\""), slurp(file));

    fs::rename(dir, root + "/moved");
    check("project: moved as a whole, it still knows its folder", core::load_project_file(root + "/moved/demo.naomi", q, why) && q.folder == root + "/moved" &&
          q.tabs[0].path == root + "/moved/demo/src/a \"b\".cpp");
    fs::rename(root + "/moved", dir);

    const std::string apart = root + "/apart";
    fs::create_directories(apart);
    check("project: a folder elsewhere is written whole", core::make_project_file(apart + "/d.naomi", p, why) && has(slurp(apart + "/d.naomi"), "\"folder\": \"" + dir + "\"") &&
          core::load_project_file(apart + "/d.naomi", q, why) && q == p);

    // Saving over what somebody else wrote meanwhile
    spill(file, "{\n  \"folder\": \"demo\",\n  \"later\": [1, 2],\n  \"settings\": {\"palette\": \"dusk\", \"odd\": {\"x\": 1}, \"indent\": \"2\", \"font\": \"Hack 12\"}\n}\n");
    ::chmod(file.c_str(), 0640);
    p.settings = {{"palette", "ink"}, {"font", "Hack 9"}};
    check("project: saved", core::save_project_file(file, p, {"palette"}, why), why);
    const auto now = slurp(file);
    check("project: only what was chosen here is written over", has(now, "\"palette\": \"ink\"") && has(now, "\"indent\": \"2\"") && has(now, "\"font\": \"Hack 12\"") &&
          has(now, "\"x\": 1") && has(now, "\"later\""), now);
    check("project: its folder stays what you wrote", has(now, "\"folder\": \"demo\"") && now.find("\"folder\"") < now.find("\"settings\""));
    struct stat st{};
    ::stat(file.c_str(), &st);
    check("project: and so does who may read it", (st.st_mode & 0777) == 0640);
    p.settings.erase("palette");
    check("project: a setting taken back is gone from it", core::save_project_file(file, p, {"palette"}, why) && !has(slurp(file), "palette"));

    fs::last_write_time(file, fs::file_time_type{});
    check("project: nothing new, nothing written", core::save_project_file(file, p, {"palette"}, why) && fs::last_write_time(file) == fs::file_time_type{});

    for (const std::string bad : {"{ \"folder\": \".\", ", "[1]", "hello", ""}) {
        spill(file, bad);
        why.clear();
        check("project: not JSON is said: " + bad, !core::load_project_file(file, q, why) && !why.empty(), why);
        check("project: and never written over: " + bad, !core::save_project_file(file, p, {"palette"}, why) && slurp(file) == bad);
    }
    spill(file, "{\"settings\": {}}");
    check("project: without a folder it is none", !core::load_project_file(file, q, why) && has(why, "folder"), why);
    spill(file, R"({"folder": "..", "settings": [], "tabs": [7, {"path": ""}, {"path": "x", "line": -4, "column": "y"}], "active": 2, "expanded": "no"})");
    check("project: nonsense is left out", core::load_project_file(file, q, why) && q.folder == root && q.tabs.size() == 1 && q.active == 0 &&
          q.tabs[0] == core::Session::Tab{root + "/x", 1, 1} && q.settings.empty() && q.expanded.empty(), q.folder);

    spill(file, "{\"folder\": \"gone\", \"later\": 1}");   // it moved, and somebody said where to
    check("project: a folder that is gone is written anew", core::save_project_file(file, p, {}, why) && core::load_project_file(file, q, why) && q.folder == dir &&
          has(slurp(file), "later"), slurp(file));

    fs::remove(file);
    check("project: deleted, a save makes it again", core::save_project_file(file, p, {}, why) && core::load_project_file(file, q, why) && q == p);
    check("project: a folder that isn't there is said", !core::make_project_file(root + "/no/x.naomi", p, why) && !why.empty(), why);
    spill(file, "not a project");
    check("project: a new one replaces what you said it may", core::make_project_file(file, p, why) && core::load_project_file(file, q, why) && q == p, why);
}

void test_own(const std::string& root) {
    const std::string yours = root + "/settings.json";
    core::Settings s;
    core::Files none([](const std::string&, std::string&, std::string&) { return false; });
    core::Contents nothing;
    core::Languages no_languages;
    core::DebugPlan no_plan;
    core::Desk d{s, none, nothing, no_languages, no_plan};
    core::Choices j{d};
    std::string why, changed;
    s.set_on_change([&](const std::string& id) { changed = id; });
    choices::palette(j, d, "dusk", "Dusk");
    choices::font(j, d, "Hack 13");
    choices::check_typing(j, d, false);
    choices::build_line(j, d, "make");
    check("own: without a project there is no build command", !s.get(choices::kBuild) && j.size() == 3);
    s.save(yours, why);
    const auto before = slurp(yours);

    s.open_own({{"palette", "sky"}});
    check("own: the project's wins, the rest is yours", s.get("palette") == "sky" && s.get("font") == "Hack 13");
    changed.clear();
    check("own: a choice is the project's", choices::palette(j, d, "ink", "Ink") && s.get("palette") == "ink" && s.own().at("palette") == "ink" && changed == "palette");
    choices::font(j, d, std::nullopt);
    choices::check_typing(j, d, true);
    check("own: the standard, though yours is something else", !s.get("font") && !s.get(choices::kCheckTyping) && s.own().contains("font"));
    check("own: yours are never written", s.save(yours, why) && slurp(yours) == before);
    choices::font(j, d, "Hack 13");
    check("own: what yours is anyway isn't kept", s.get("font") == "Hack 13" && !s.own().contains("font") && s.own_chosen().contains("font"));
    j.undo();
    check("own: undone, it is the standard again", !s.get("font") && s.own().contains("font"));
    j.undo();   // the errors
    j.undo();   // the font
    j.undo();   // Ink
    check("own: undone to how the project was opened", s.own() == core::Settings::Own{{"palette", "sky"}});
    j.redo();
    s.close_own();
    check("own: closed, all is yours again", s.get("palette") == "dusk" && s.get("font") == "Hack 13" && s.get(choices::kCheckTyping) == "no");
    j.undo();
    check("own: a step of a project that is shut touches nothing", s.get("palette") == "dusk" && s.save(yours, why) && slurp(yours) == before);
}

void test_build_line(const std::string& root) {
    const std::string dir = root + "/b-project", code = dir + "/b";
    fs::create_directories(code);
    const auto with = [&](const std::string& line) { return core::built_with(core::find_project(dir), dir, line, "/home/s"); };
    check("build command: none is none", !with("  ").build);
    auto p = with("sh -c 'exit 3'");
    check("build command: in the code's folder, as typed", p.build && p.folder == code && p.build->shown == "sh -c 'exit 3'" && p.build->args.size() == 3 &&
          p.build->args[0].ends_with("/sh") && p.build->args[2] == "exit 3" && p.build->missing.empty() && p.build->reads_files, p.folder);
    check("build command: a variable first", with("A=1 sh x").build->args[0] == "/usr/bin/env" && with("A=1 sh x").build->args[1] == "A=1");
    check("build command: not installed is said", has(with("no-such-tool-x").build->missing, "not installed"));
    check("build command: nor there", has(with("./mk").build->missing, "There is no ./mk"));
    spill(code + "/mk", "#!/bin/sh\n");
    check("build command: nor allowed", has(with("./mk").build->missing, "chmod +x"));
    ::chmod((code + "/mk").c_str(), 0755);
    check("build command: a script of its own", with("./mk -j").build->missing.empty() && with("./mk -j").build->args[0] == code + "/mk");
    check("build command: no shell reads it", has(with("sh a && sh b").build->missing, "shell"));
    spill(code + "/build.sh", "#!/bin/sh\n");
    spill(code + "/install.sh", "#!/bin/sh\n");
    check("build command: in place of build.sh, the others stay", with("./mk").build->shown == "./mk" && with("./mk").install && with("").build->shown == "./build.sh");
}

void test_usual() {
    using I = core::Indent;
    const auto two = core::usual_indent("2"), tab = core::usual_indent("tab");
    check("usual indent: read", two == I{false, 2, 4} && tab == I{true, 4, 4} && core::usual_indent(std::nullopt) == I{} && core::usual_indent("99") == I{} && core::usual_indent("x") == I{});
    check("usual indent: where nobody says", core::indent_for({}, false, false, two) == two && core::indent_for({}, false, false, tab) == tab);
    check("usual indent: the text has the say before it", core::indent_for({}, false, true, two).tabs && core::indent_for({}, false, false, tab, 4) == I{false, 4, 4} &&
          core::indent_for({}, false, false, two, 4) == I{false, 4, 4} && core::indent_for({}, false, false, {}, 2) == two);
    check("usual indent: words lined up aren't indented", core::indent_for({}, false, false, two, 7) == two);
    core::EditorRules r;
    r.tabs = false;
    r.indent = 8;
    check("usual indent: and the .editorconfig", core::indent_for(r, false, false, tab) == I{false, 8, 4} && core::indent_for(r, false, false, two, 4) == I{false, 8, 4});
}
}  // namespace

void test_project_file() {
    const std::string root = (fs::canonical(fs::temp_directory_path()) / ("naomi_selftest_project_" + std::to_string(::getpid()))).string();
    fs::remove_all(root);
    fs::create_directories(root);
    test_file(root);
    test_own(root);
    test_build_line(root);
    test_usual();
    fs::remove_all(root);
}
