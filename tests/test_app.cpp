#include "core/Document.hpp"
#include "core/OpenTarget.hpp"
#include "core/Recents.hpp"
#include "core/Shortcuts.hpp"
#include "selftest.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include <unistd.h>

namespace core = naomi::core;

void test_app() {
    {   // FILE:LINE
        const std::set<std::string> disk = {"/p/build.sh", "/p/notes:20", "/p/a:1"};
        const auto is = [&](const std::string& arg, const std::string& path, int line, int col) {
            const auto t = core::parse_target(arg, [&](const std::string& p) { return disk.contains(p); });
            check("target: " + arg, t.path == path && t.line == line && t.column == col,
                  t.path + " | " + std::to_string(t.line) + " | " + std::to_string(t.column));
        };
        is("/p/build.sh", "/p/build.sh", 0, 0);
        is("/p/build.sh:20", "/p/build.sh", 20, 0);
        is("/p/build.sh:20:7", "/p/build.sh", 20, 7);
        is("/p/build.sh:20:", "/p/build.sh", 20, 0);
        is("/p/build.sh:20:7:", "/p/build.sh", 20, 7);
        is("/p/build.sh:abc", "/p/build.sh:abc", 0, 0);
        is("/p/build.sh:-3", "/p/build.sh:-3", 0, 0);
        is("/p/build.sh:99999999999", "/p/build.sh:99999999999", 0, 0);
        is("/p/notes:20", "/p/notes:20", 0, 0);
        is("/p/notes:20:5", "/p/notes:20", 5, 0);
        is("/p/a:1:2:3", "/p/a:1", 2, 3);
        is("/p/new.txt", "/p/new.txt", 0, 0);
        is("/p/new.txt:4", "/p/new.txt", 4, 0);

        const std::vector<std::string> in = {"naomi", "--help", "build.sh:20", "/x/y", "file:///z", "--", "-odd"};
        const std::vector<std::string> want = {"naomi", "--help", "/p/build.sh:20", "/x/y", "file:///z", "--", "/p/-odd"};
        check("args: file names made absolute, the rest left alone", core::absolute_args(in, "/p") == want);
        const auto tmp = std::filesystem::canonical(std::filesystem::temp_directory_path());
        check("args: one file, one name", core::tidy_path((tmp / "." / "x.txt").string()) == (tmp / "x.txt").string());
    }
    {   // Recents: the list, and the JSON round trip
        std::vector<std::string> l;
        core::recents_add(l, "/a");
        core::recents_add(l, "/b");
        core::recents_add(l, "/c");
        check("recents: newest first", l.size() == 3 && l.front() == "/c");
        core::recents_add(l, "/a");
        check("recents: re-add moves to front (no dup)",
              l.size() == 3 && l.front() == "/a");
        core::recents_add(l, "/x/");
        check("recents: trailing slash normalised",
              std::find(l.begin(), l.end(), "/x") != l.end() &&
              std::find(l.begin(), l.end(), "/x/") == l.end());
        std::vector<std::string> cap;
        for (int i = 0; i < 20; ++i)
            core::recents_add(cap, "/p" + std::to_string(i), 8);
        check("recents: trim to max (8)", cap.size() == 8 && cap.front() == "/p19");

        const std::string base =
            (std::filesystem::temp_directory_path() / ("naomi_selftest_recents_" + std::to_string(::getpid()))).string();
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        const std::string live = base + "/live";
        std::filesystem::create_directories(live, ec);
        const std::string file = base + "/recent.json";

        std::vector<std::string> to_save = {live, base + "/GONE"};
        check("recents: save ok", core::save_recents(file, to_save));
        auto loaded = core::load_recents(file);
        check("recents: load prunes the missing path",
              loaded.size() == 1 && loaded.front() == live);
        check("recents: missing file -> empty",
              core::load_recents(base + "/nope.json").empty());
        std::filesystem::remove_all(base, ec);
    }
    {   // The document's names
        // The shared naming rule (menu, Recent page, welcome page).
        const auto lab = core::recents_labels({"/home/s/notes.txt", "/home/s/work/notes.txt", "/home/s/plan.txt"});
        check("recents labels: unique names stay bare", lab.size() == 3 && lab[2] == "plan.txt", lab.size() == 3 ? lab[2] : "");
        check("recents labels: a clash gets its parent folder",
              lab[0] == "notes.txt  (s)" && lab[1] == "notes.txt  (work)", lab[0] + " | " + lab[1]);
        check("recents labels: trailing slash still names it",
              core::recents_labels({"/x/Proj/"}).front() == "Proj");
        check("recents labels: no entries, no labels", core::recents_labels({}).empty());

        core::DocState d;
        check("title: closed -> just the app", core::window_title("Naomi", d) == "Naomi");
        d.open = true;
        check("title: untitled", core::window_title("Naomi", d) == "Untitled \u2014 Naomi", core::window_title("Naomi", d));
        d.path = "/home/s/notes.txt";
        check("title: the file's name", core::window_title("Naomi", d) == "notes.txt \u2014 Naomi", core::window_title("Naomi", d));
        d.dirty = true;
        check("title: a dot while unsaved", core::window_title("Naomi", d) == "\u2022 notes.txt \u2014 Naomi", core::window_title("Naomi", d));
        d.path = "/home/s/.bashrc";
        check("title: a dotfile is named, not blank", core::doc_display_name(d) == ".bashrc", core::doc_display_name(d));

        // The commands that need a document: Close is one, and each with a key
        // is a wired registry row, so greying it greys the key too.
        const auto& da = core::doc_actions();
        check("doc actions: close is a document command",
              std::find(da.begin(), da.end(), "close") != da.end());
        int keyed = 0;
        for (const auto& r : core::shortcut_registry())
            for (const auto& a : da)
                if (r.action == "win." + a && !r.accels.empty()) ++keyed;
        check("doc actions: every one has a key", keyed == static_cast<int>(da.size()), std::to_string(keyed));
        bool ctrl_w = false;
        for (const auto& r : core::shortcut_registry())
            if (r.action == "win.close") ctrl_w = std::find(r.accels.begin(), r.accels.end(), "<Ctrl>w") != r.accels.end();
        check("doc actions: Close is Ctrl+W", ctrl_w);
    }
    {   // Shortcuts: one list drives the keys and the window that shows them
        namespace sc = naomi::core;

        check("shortcuts: format_accel renders modifiers + key",
              sc::format_accel("<Ctrl><Shift>n") == "Ctrl+Shift+N",
              sc::format_accel("<Ctrl><Shift>n"));
        check("shortcuts: format_accel maps a named key to its glyph",
              sc::format_accel("<Ctrl>question") == "Ctrl+?",
              sc::format_accel("<Ctrl>question"));

        {
            sc::ShortcutSpec derived; derived.accels = {"<Ctrl>question", "<Ctrl>slash"};
            check("shortcuts: display_keys derives + joins accels",
                  derived.display_keys() == "Ctrl+?  /  Ctrl+/",
                  derived.display_keys());
            sc::ShortcutSpec doc; doc.keys = "Click a recent";
            check("shortcuts: display_keys prefers an explicit key string",
                  doc.display_keys() == "Click a recent");
        }

        check("shortcuts: registry is populated",
              !sc::shortcut_registry().empty(),
              std::to_string(sc::shortcut_registry().size()) + " specs");
        check("shortcuts: registry is accel-collision-free",
              sc::find_accel_collisions().empty(),
              sc::find_accel_collisions().empty()
                  ? "clean" : sc::find_accel_collisions().front());

        // Sections authored A-Z + contiguous: the dialog walks linearly and
        // starts a heading on change, so a stray out-of-order row would split a
        // section into two headings.
        {
            std::vector<std::string> secs;
            for (const auto& r : sc::shortcut_registry())
                if (secs.empty() || secs.back() != r.section) secs.push_back(r.section);
            std::vector<std::string> sorted = secs;
            std::sort(sorted.begin(), sorted.end());
            check("shortcuts: sections are contiguous and A-Z ordered", secs == sorted);
        }

        // The doc-only half of the paradigm: a gesture row documents without
        // binding (no accels), but must still show keys.
        {
            bool ok = true, saw_doc_only = false;
            for (const auto& r : sc::shortcut_registry())
                if (r.action.empty()) {
                    saw_doc_only = true;
                    if (!r.accels.empty() || r.keys.empty()) ok = false;
                }
            check("shortcuts: a doc-only row binds nothing but still displays keys",
                  ok && saw_doc_only);
        }
    }
    {   // The skin
        std::ifstream f(std::string(NAOMI_SOURCE_DIR) + "/resources/naomi.css");
        const std::string css((std::istreambuf_iterator<char>(f)), {});
        check("skin: naomi.css is there", !css.empty());
        bool clean = true;   // GTK drops everything after a double hyphen in a comment
        for (std::size_t i = css.find("/*"); i != std::string::npos; i = css.find("/*", i + 2)) {
            const auto end = css.find("*/", i);
            clean = clean && end != std::string::npos && css.substr(i, end - i).find("--") == std::string::npos;
        }
        check("skin: no double hyphen in a comment", clean);
        check("skin: braces balance", std::count(css.begin(), css.end(), '{') == std::count(css.begin(), css.end(), '}'));
    }
}
