#include "core/QuickOpen.hpp"
#include "core/Session.hpp"
#include "core/Workspace.hpp"
#include "selftest.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <unistd.h>

// The tree, quick open, and the session.

namespace core = naomi::core;
namespace fs = std::filesystem;

void test_folder() {
    const fs::path root = fs::temp_directory_path() / ("naomi_selftest_folder_" + std::to_string(::getpid()));
    fs::remove_all(root);
    const auto touch = [&](const std::string& p) {
        fs::create_directories((root / p).parent_path());
        std::ofstream(root / p) << "x\n";
    };
    for (const char* p : {"src/main.cpp", "src/core/Files.cpp", "file10.txt", "file2.txt", "File3.txt", "build/junk.o",
                          "build-debug/junk.o", ".git/config", ".gitignore", "builder.txt", "src/build/deep.o"}) touch(p);
    const std::string r = root.string();
    std::string why;

    check("hidden: build folders and .git", core::hidden_entry("build", true, false) && core::hidden_entry("build-x", true, false) &&
          core::hidden_entry(".git", true, false) && core::hidden_entry(".git", false, false));
    check("hidden: not a file called build, nor a dotfile", !core::hidden_entry("build", false, false) &&
          !core::hidden_entry("build-me.sh", false, false) && !core::hidden_entry(".gitignore", false, false) &&
          !core::hidden_entry("builder", true, false));
    check("hidden: a save in progress, always", core::hidden_entry(".a.txt.naomi-a1B2c3", false, true) &&
          !core::hidden_entry("a.naomi-a1B2c3", false, false) && !core::hidden_entry(".naomi-a1B2c3", false, false));

    check("order: numbers count", core::name_before("file2", "file10") && !core::name_before("file10", "file2"));
    check("order: capitals don't", core::name_before("Alpha", "beta") && core::name_before("alpha", "Beta"));
    {
        const std::vector<std::string> odd = {"a", "A", "a1", "a01", "a001b", "a1b", "", "z", "10", "9", "a.b", "é"};
        bool strict = true;
        for (const auto& x : odd) for (const auto& y : odd)
            strict = strict && (x == y ? !core::name_before(x, y) : core::name_before(x, y) != core::name_before(y, x));
        check("order: always the same way round", strict);
    }
    check("inside: by whole names", core::is_inside("/a/b/c", "/a/b") && core::is_inside("/a/b", "/a/b") &&
          !core::is_inside("/a/bc", "/a/b") && core::is_inside("/a", "/") && !core::is_inside("/a", ""));
    check("moved: a file in a renamed folder", core::moved_path("/a/b/c", "/a/b", "/a/x") == "/a/x/c" &&
          core::moved_path("/a/bc", "/a/b", "/a/x") == "/a/bc");

    core::FolderTree t;
    const auto names = [&] {
        std::string s;
        for (const auto& row : t.rows()) s += std::string(static_cast<std::size_t>(row.depth), '>') + row.name + " ";
        return s;
    };
    t.open(r);
    check("tree: folders first, junk left out", names() == "src .gitignore builder.txt file2.txt File3.txt file10.txt ", names());
    check("tree: expand", t.expand(r + "/src", why) && names().starts_with("src >core >main.cpp .gitignore"), names());
    check("tree: a hidden file is not revealed, and opens nothing", !t.reveal(r + "/src/build/deep.o") && t.expanded().size() == 1);
    t.collapse(r + "/src");
    check("tree: reveal opens the way", t.reveal(r + "/src/core/Files.cpp") && names().starts_with("src >core >>Files.cpp >main.cpp"), names());
    check("tree: only what shows is watched", t.watched().size() == 3);
    t.collapse(r + "/src");
    check("tree: a shut folder is not watched", t.watched().size() == 1);
    t.expand(r + "/src", why);
    check("tree: what was open inside is still open", t.find(r + "/src/core/Files.cpp") >= 0);
    touch("src/new.cpp");
    check("tree: follows the disk", t.refresh() && t.find(r + "/src/new.cpp") > 0);
    fs::rename(root / "src", root / "lib");
    t.moved(r + "/src", r + "/lib");
    t.refresh();
    check("tree: a renamed folder stays open", t.find(r + "/lib/core/Files.cpp") >= 0 && t.find(r + "/src") < 0);
    t.show_all(true);
    check("tree: show all", t.find(r + "/build") >= 0 && t.find(r + "/.git") >= 0);
    t.show_all(false);
    check("tree: a folder that isn't there can't be expanded", !t.expand(r + "/nope", why) && !why.empty(), why);
    const auto open = t.expanded();
    core::FolderTree again;
    again.open(r);
    again.set_expanded(open);
    check("tree: comes back as it was", again.rows() == t.rows());

    fs::create_directory_symlink(root, root / "lib/round");   // a link back up
    bool cut = true;
    auto all = core::all_files(r, false, cut);
    std::sort(all.begin(), all.end());
    const std::vector<std::string> want = {".gitignore", "File3.txt", "builder.txt", "file10.txt", "file2.txt",
                                           "lib/core/Files.cpp", "lib/main.cpp", "lib/new.cpp"};
    check("all files: every one once, no junk, no going round", all == want && !cut, std::to_string(all.size()));
    check("all files: stops at the limit and says so", core::all_files(r, false, cut, {}, 3).size() == 3 && cut);
    check("all files: stops when told", core::all_files(r, false, cut, [] { return true; }).empty());
    fs::remove_all(root / "lib/round");

    core::QuickOpen q;
    q.set_files({"docs/shell.md", "src/Shell.cpp", "src/Shell_bindings.cpp", "include/Shell.hpp", "src/shell/main.cpp",
                 "tests/nutshell.txt", "README.md"});
    const auto first = [&](const std::string& typed) { const auto h = q.find(typed); return h.empty() ? "-" : h.front(); };
    check("quick open: nothing typed is the list as it came", q.find("").size() == 7 && first("") == "docs/shell.md");
    check("quick open: a whole name", first("shell.hpp") == "include/Shell.hpp", first("shell.hpp"));
    check("quick open: two words", first("shell bind") == "src/Shell_bindings.cpp", first("shell bind"));
    check("quick open: a path", first("src/sh") == "src/Shell.cpp", first("src/sh"));
    check("quick open: letters in order", first("shbi") == "src/Shell_bindings.cpp", first("shbi"));
    check("quick open: the name beats the folder, the start beats the middle", q.find("shell").back() == "src/shell/main.cpp" &&
          q.find("shell")[4] == "tests/nutshell.txt");
    check("quick open: no match", first("zzz") == "-");
    check("quick open: no more than asked", q.find("s", 2).size() == 2);

    const std::string file = r + "/deep/session.json";
    check("session: none yet is a fresh one", core::load_session(file) == core::Session{});
    core::Session s;
    s.tabs = {{"/a/b.cpp", 12, 3, true}, {"/a/\"odd\" é.txt", 1, 1}};
    s.active = 1;
    s.folder = "/a";
    s.preview_shown = true;
    s.preview_share = 62;
    s.info_shown = true;
    s.expanded = {"/a/src"};
    s.tree_shown = false;
    s.tree_width = 333;
    s.width = 900;
    s.height = 600;
    s.maximized = true;
    s.zoom = 130;
    s.project = "/a/a.naomi";
    s.tree_blank = true;
    check("session: round trip", core::save_session(file, s, why) && core::load_session(file) == s, why);
    std::ofstream(file) << R"({"tabs": [7, {"path": ""}, {"path": "/x", "line": -4, "column": "y"}], "active": 2, "width": 1, "folder": 3})";
    const auto odd = core::load_session(file);
    check("session: nonsense is left out", odd.tabs.size() == 1 && odd.tabs[0] == core::Session::Tab{"/x", 1, 1} && odd.active == 0 &&
          odd.width == 400 && odd.folder.empty());
    std::ofstream(file) << "{ half a";
    check("session: a broken file is a fresh start", core::load_session(file) == core::Session{});
    fs::remove_all(root);
}
