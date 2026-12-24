#include "core/Search.hpp"
#include "selftest.hpp"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

// What counts as a match, what a replace would make of it, and the walk
// through a folder. Nothing here writes to a file: that is test_replace.cpp.

namespace core = naomi::core;
namespace fs = std::filesystem;

namespace {

using core::Query;

// "at-end at-end ..." of every match, or the complaint.
std::string places(const Query& q, const std::string& text) {
    std::string why, out;
    const auto f = core::Finder::make(q, why);
    if (!f) return "! " + why;
    std::vector<core::Match> all;
    if (!f->find(text, all, why)) return "! " + why;
    for (const auto& m : all) out += (out.empty() ? "" : " ") + std::to_string(m.begin) + "-" + std::to_string(m.end);
    return out;
}

void finds(const std::string& name, const Query& q, const std::string& text, const std::string& want) {
    const auto got = places(q, text);
    check("find: " + name, got == want, got);
}

void becomes(const std::string& name, const Query& q, const std::string& text, const std::string& with, const std::string& want) {
    std::string why, out;
    const auto f = core::Finder::make(q, why);
    std::vector<core::Edit> edits;
    const bool ok = f && f->plan(text, with, edits, why) && core::apply_edits(text, edits, out);
    check("replace: " + name, ok && out == want, ok ? out : why);
    std::string back;
    check("replace: " + name + ", and back", ok && core::apply_edits(out, core::reverse_edits(edits), back) && back == text, back);
}

void spill(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}

}  // namespace

void test_search() {
    const Query plain{"foo"}, exact{"foo", true}, word{"foo", false, true};
    finds("either case", plain, "foo Foo xFOOx", "0-3 4-7 9-12");
    finds("this case only", exact, "foo Foo xFOOx foo", "0-3 14-17");
    finds("whole words", word, "foo foobar a_foo (foo) foo", "0-3 18-21 23-26");
    finds("whole word beside an apostrophe or a dot", {"don", false, true}, "don't obj.don", "0-3 10-13");
    finds("a word that starts with a sign", {"(x", false, true}, "f(x) g(xy)", "1-3");
    finds("signs mean themselves", {"a.b*(c)[\\d]$^|"}, "a.b*(c)[\\d]$^| aab", "0-14");
    finds("capitals outside ASCII", {"éCOLE"}, "École", "0-6");
    finds("whole words outside ASCII", {"col", false, true}, "écol col", "6-9");
    finds("nothing", plain, "bar", "");
    finds("in nothing", plain, "", "");
    finds("overlaps count once", {"aa"}, "aaaaa", "0-2 2-4");
    finds("a regular expression", {"f(o+)", false, false, true}, "fo foo f", "0-2 3-6");
    finds("^ and $ are each line's", {"^a|b$", false, false, true}, "ab\nab", "0-1 1-2 3-4 4-5");
    finds("$ with Windows line endings", {"b$", false, false, true}, "ab\r\nab\r\n", "1-2 5-6");
    finds("across lines", {"a\\nb", false, false, true}, "a\nb", "0-3");
    finds("a dot stays on its line", {"a.*", false, false, true}, "ab\nac", "0-2 3-5");
    finds("an empty match is none", {"x*", false, false, true}, "axxb", "1-3");
    finds("whole words, with a choice", {"foo|bar", false, true, true}, "foobar bar foo", "7-10 11-14");
    finds("looking behind", {"(?<=a)b", false, false, true}, "ab bb ab", "1-2 7-8");
    finds("\\K does not go backwards", {"a\\Kb|ab", false, false, true}, "abab", "1-2 3-4");
    {
        std::string why;
        check("find: nothing typed is no search, and no mistake", !core::Finder::make({""}, why) && why.empty());
        const auto bad = places({"f(o", false, false, true}, "foo");
        check("find: a half-typed expression says what is wrong", bad.find("parenthesis") != std::string::npos, bad);
        check("find: brackets are fine when it isn't one", places({"f(o"}, "f(o") == "0-3");
        const auto slow = places({"(a+)+$", false, false, true}, std::string(60, 'a') + "b");
        check("find: one that would take for ever gives up and says so", slow == "" || slow.find("too long") != std::string::npos, slow);
        const auto slower = places({"(x+x+)+y(?=(.))\\2", false, false, true}, std::string(80, 'x'));
        check("find: another", slower == "" || slower.find("too long") != std::string::npos, slower);
        std::string big;
        for (int i = 0; i < 200000; ++i) big += "a line with foo in it\n";
        const auto f = core::Finder::make(plain, why);
        std::vector<core::Match> all;
        check("find: 200,000 in 4 MB", f->find(big, all, why) && all.size() == 200000, std::to_string(all.size()));
        all.clear();
        int asked = 0;
        f->find(big, all, why, [&] { return ++asked > 10; });
        check("find: stops when told", all.size() <= 10, std::to_string(all.size()));
    }

    becomes("plain", plain, "foo Foo bar", "quux", "quux quux bar");
    becomes("with nothing", {"foo "}, "foo foo bar", "", "bar");
    becomes("growing and shrinking", {"a|bbbb", false, false, true}, "a bbbb a bbbb", "cc", "cc cc cc cc");
    becomes("a \\1 that isn't an expression is typed text", plain, "foo", "\\1\\n$&", "\\1\\n$&");
    becomes("groups", {"(\\w+)=(\\w+)", false, false, true}, "a=b, c=d", "\\2=\\1 [\\0]", "b=a [a=b], d=c [c=d]");
    becomes("a group that took no part", {"(a)|(b)", false, false, true}, "ab", "<\\1\\2>", "<a><b>");
    becomes("\\n, \\t and \\\\", {", ", false, false, true}, "a, b", "\\n\\t\\\\", "a\n\t\\b");
    becomes("a group's text is not read again", {"(.+)", false, false, true}, "\\1\\n", "x\\1", "x\\1\\n");
    becomes("an unknown \\ stays", {"a", false, false, true}, "a", "\\d\\", "\\d\\");
    becomes("the same thing is no edit", {"foo", false, true, false}, "foo", "foo", "foo");
    becomes("what it made is not searched again", {"a"}, "aa", "aa", "aaaa");
    becomes("letters of more than one byte", {"é"}, "éaé→é", "日本", "日本a日本→日本");
    {
        std::string why, out = "as it was";
        const auto f = core::Finder::make({"(a)", false, false, true}, why);
        check("replace: a group that isn't there", f->replacement_trouble("\\2").find("no group 2") != std::string::npos, f->replacement_trouble("\\2"));
        check("replace: \\\\2 is not a group", f->replacement_trouble("\\\\2").empty() && f->replacement_trouble("\\1\\0").empty());
        std::vector<core::Edit> edits;
        check("replace: and then nothing is planned", !f->plan("aaa", "\\2", edits, why) && edits.empty());
        // Named, not written in the call: newer GCCs warn (wrongly) about a
        // temporary list inside && ("dangling pointer").
        const std::vector<core::Edit> elsewhere{{1, "x", "y"}}, beyond{{9, "", "y"}}, over_the_end{{2, "cd", "y"}};
        const std::vector<core::Edit> backwards{{2, "a", "x"}, {0, "a", "x"}};
        check("edits: refused on another text", !core::apply_edits("abc", elsewhere, out) && out == "as it was");
        check("edits: refused past the end", !core::apply_edits("abc", beyond, out) && !core::apply_edits("abc", over_the_end, out));
        check("edits: refused out of order", !core::apply_edits("abab", backwards, out));
    }

    {   // Which files
        const auto in = [](const std::string& f, const std::string& p) { return core::in_filter(f, p); };
        check("filter: blank is everything", in("", "a/b.c") && in(" , ", "a/b.c"));
        check("filter: by name", in("*.cpp, *.hpp", "src/x.hpp") && !in("*.cpp", "src/x.hpp") && in("*.CPP", "x.cpp"));
        check("filter: by folder", in("src", "src/core/x.c") && in("core/", "src/core/x.c") && !in("cor", "src/core/x.c"));
        check("filter: by path", in("src/core", "src/core/x.c") && in("src/*.c", "src/core/x.c") && !in("core/x.c", "src/core/x.c"));
        check("filter: leaving out", !in("!third_party", "third_party/json.hpp") && in("!third_party", "src/x.c") &&
              !in("*.hpp, !third_party", "third_party/json.hpp") && in("*.hpp, !third_party", "a.hpp") && !in("*.hpp, !x", "a.c"));
    }

    // A folder
    const fs::path root = fs::temp_directory_path() / ("naomi_selftest_search_" + std::to_string(::getpid()));
    fs::remove_all(root);
    spill(root / "b.txt", "one\n\tint foo = 1;  // foo\nthree\n");
    spill(root / "a10.txt", "foo");
    spill(root / "a2.txt", "é foo\r\nfoo\r\n");
    spill(root / "sub/c.cpp", "no such thing\n");
    spill(root / "sub/d.cpp", "foo\n");
    spill(root / "build/x.txt", "foo\n");
    spill(root / ".git/config", "foo\n");
    spill(root / "blob.bin", std::string("foo\0foo", 7));
    spill(root / "win.txt", "caf\xE9 foo\n");
    spill(root / "open.txt", "nothing on the disk\n");
    fs::create_symlink("b.txt", root / "link.txt");
    std::string why;
    core::SearchJob job;
    job.root = root.string();
    job.finder = core::Finder::make(plain, why);
    job.unsaved[(root / "open.txt").string()] = "typed foo\n";
    std::vector<core::FileHits> got;
    const auto run = [&](const core::Stop& stop = {}) {
        got.clear();
        return core::search_folder(job, [&](core::FileHits&& f) { got.push_back(std::move(f)); }, {}, stop);
    };
    const auto names = [&] {
        std::string out;
        for (const auto& f : got) out += f.shown + ":" + std::to_string(f.hits.size()) + " ";
        return out;
    };
    auto tally = run();
    check("folder: the files, in the tree's order; no links, no build", names() == "a2.txt:2 a10.txt:1 b.txt:2 open.txt:1 sub/d.cpp:1 win.txt:1 ", names());
    check("folder: counts what it could not read", tally.skipped == 1 && tally.files == 7, std::to_string(tally.skipped) + ", " + std::to_string(tally.files));
    {
        const auto& h = got[2].hits;
        check("folder: line, column, length", h[0].line == 2 && h[0].column == 6 && h[0].length == 3 && h[1].column == 19,
              std::to_string(h[0].line) + ":" + std::to_string(h[0].column) + " " + std::to_string(h[1].column));
        check("folder: the line round it, without the indent", h[0].before == "int " && h[0].after == " = 1;  // foo", h[0].before + "|" + h[0].after);
        check("folder: columns are characters; line endings are not text",
              got[0].hits[0].column == 3 && got[0].hits[1].line == 2 && got[0].hits[0].after.empty() && got[5].hits[0].column == 6);
        check("folder: a tab's text wins over the disk's", got[3].unsaved && !got[2].unsaved && got[3].hits[0].before == "typed ");
    }
    job.show_all = true;
    run();
    check("folder: build and .git when asked", names().starts_with(".git/config:1 ") && names().find("build/x.txt:1") != std::string::npos, names());
    job.show_all = false;
    job.only = "*.cpp";
    run();
    check("folder: only some files", names() == "sub/d.cpp:1 ", names());
    job.only.clear();
    job.max = 3;
    tally = run();
    check("folder: stops at the most it will list, and says so", names() == "a2.txt:2 a10.txt:1 " && tally.too_many_hits, names());
    job.max = 8;
    tally = run();
    check("folder: exactly the most is not too many", got.size() == 6 && !tally.too_many_hits);
    run([&] { return !got.empty(); });
    check("folder: stops when told", got.size() == 1);
    {   // from another thread, as the app does
        std::atomic<bool> enough = false;
        std::atomic<int> read = 0;
        for (int i = 0; i < 300; ++i) spill(root / "many" / (std::to_string(i) + ".txt"), "foo\n");
        std::thread t([&] {
            core::search_folder(job, [](core::FileHits&&) {}, [&](const core::SearchTally&) {
                ++read;
                while (!enough) std::this_thread::yield();
            }, [&] { return enough.load(); });
        });
        while (read == 0) std::this_thread::yield();
        enough = true;
        t.join();
        check("folder: a thread that is told to stop does", read == 1, std::to_string(read));
        fs::remove_all(root / "many");
    }
    {   // Very long lines, cut on whole characters
        const std::string pad(300, 'x');
        std::string many;
        for (int i = 0; i < 200; ++i) many += "é";
        spill(root / "long.txt", many + "foo" + many);
        job.only = "long.txt";
        run();
        const auto& h = got.at(0).hits.at(0);
        check("folder: a long line is cut short", h.before.size() < 70 && h.after.size() < 250 && core::valid_utf8(h.before) &&
              core::valid_utf8(h.after) && h.before.starts_with("…") && h.after.ends_with("…") && h.column == 201);
        fs::remove(root / "long.txt");
    }
    {   // The plan: ticked ones only
        job.only = "b.txt";
        run();
        got[0].hits[0].on = false;
        const auto edits = core::plan_file(got[0], *job.finder, "bar");
        std::string out;
        const std::string text = "one\n\tint foo = 1;  // foo\nthree\n";
        check("plan: leaves out what isn't ticked", core::apply_edits(text, edits, out) && out == "one\n\tint foo = 1;  // bar\nthree\n", out);
        check("plan: the text it is for", got[0].text == core::stamp_of(text));
    }
    fs::remove_all(root);
}
