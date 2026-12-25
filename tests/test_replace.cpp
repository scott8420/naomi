#include "core/Choices.hpp"
#include "selftest.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

// Replace in the folder, on real files, with tabs that are open on some of
// them. The rules: only a text the edits were made for is written, unsaved text
// is never lost or saved for you, and one undo puts all of it back.

namespace core = naomi::core;
namespace choices = naomi::core::choices;
namespace fs = std::filesystem;

namespace {

std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
void spill(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }

struct FakeTab {
    std::string text;
    bool dirty = false;
    core::Format format;
    core::Stamp stamp;
};

struct Bench {
    fs::path w;
    core::Settings settings;
    core::Files files{[](const std::string&, std::string&, std::string& why) { why = "No Trash."; return false; }};
    core::Contents contents;
    core::Languages languages;
    core::DebugPlan plan;
    core::Desk desk{settings, files, contents, languages, plan};
    core::Choices j{desk};
    std::map<std::string, FakeTab> tabs;
    std::shared_ptr<const core::Finder> finder;

    explicit Bench(const fs::path& r) : w(r) {
        fs::remove_all(w);
        fs::create_directories(w);
        contents.set_door([this] { return j.open(); });
        contents.set_open_texts([this](const std::string& path) -> std::optional<core::OpenText> {
            const auto it = tabs.find(path);
            if (it == tabs.end()) return std::nullopt;
            FakeTab* t = &it->second;
            return core::OpenText{t->text, t->dirty, t->format, t->stamp, [t](const auto& edits, const auto& saved) {
                core::apply_edits(t->text, edits, t->text);
                if (saved) { t->stamp = *saved; t->dirty = false; }
            }};
        });
        for (const char* n : {"a.txt", "b.txt", "c.txt"}) spill(w / n, std::string(n) + ": one foo, two foo\n");
    }
    std::string at(const std::string& n) const { return (w / n).string(); }
    FakeTab& open(const std::string& n) {
        core::TextFile f;
        std::string why;
        core::read_text_file(at(n), f, why);
        return tabs[at(n)] = {f.text, false, f.format, f.stamp};
    }
    // Searches as the app does.
    std::vector<core::FileHits> search(const std::string& what = "foo") {
        std::string why;
        core::SearchJob job;
        job.root = w.string();
        job.finder = finder = core::Finder::make({what, true}, why);
        for (const auto& [p, t] : tabs) if (t.dirty) job.unsaved[p] = t.text;
        std::vector<core::FileHits> out;
        core::search_folder(job, [&](core::FileHits&& f) { out.push_back(std::move(f)); }, {}, {});
        return out;
    }
    bool replace(const std::vector<core::FileHits>& hits, const std::string& with) {
        std::vector<choices::FileEdits> all;
        for (const auto& f : hits) all.push_back({f.path, f.text, core::plan_file(f, *finder, with)});
        return choices::replace(j, desk, "foo", with, std::move(all));
    }
    std::string disk(const std::string& n) const { return slurp(w / n); }
};

}  // namespace

void test_replace() {
    const fs::path root = fs::temp_directory_path() / ("naomi_selftest_replace_" + std::to_string(::getpid()));
    {   // Three files, one step
        Bench b(root);
        fs::permissions(b.w / "b.txt", fs::perms(0750));
        check("replace: three files", b.replace(b.search(), "bar") && b.disk("a.txt") == "a.txt: one bar, two bar\n" &&
              b.disk("b.txt") == "b.txt: one bar, two bar\n" && b.disk("c.txt") == "c.txt: one bar, two bar\n");
        check("replace: is one step, with a name", b.j.size() == 1 && b.j.undo_label() == "Replace “foo” with “bar” in 3 Files", b.j.undo_label());
        check("replace: the x on a script stays", fs::status(b.w / "b.txt").permissions() == fs::perms(0750));
        b.j.undo();
        check("replace: one undo for all of it", b.disk("a.txt") == "a.txt: one foo, two foo\n" &&
              b.disk("b.txt") == "b.txt: one foo, two foo\n" && b.disk("c.txt") == "c.txt: one foo, two foo\n");
        b.j.redo();
        check("replace: and one redo", b.disk("c.txt") == "c.txt: one bar, two bar\n" && b.contents.trouble().empty());
        check("replace: no stray write", b.contents.strays() == 0);
    }
    {   // Nothing to change is no step
        Bench b(root);
        check("replace: with itself is no step", !b.replace(b.search(), "foo") && b.j.size() == 0 && b.contents.trouble().empty());
    }
    {   // One changed between the search and the replace
        Bench b(root);
        const auto hits = b.search();
        spill(b.w / "b.txt", "a git pull put foo here\n");
        fs::remove(b.w / "c.txt");
        check("changed since: the others are done", b.replace(hits, "bar") && b.disk("a.txt") == "a.txt: one bar, two bar\n");
        check("changed since: it is left alone", b.disk("b.txt") == "a git pull put foo here\n" && !fs::exists(b.w / "c.txt"));
        const auto why = b.contents.trouble();
        check("changed since: both are named", why.find("“b.txt”: It has changed") != std::string::npos && why.find("“c.txt”") != std::string::npos, why);
        check("changed since: said once", b.contents.trouble().empty());
        b.j.undo();
        check("changed since: undo touches only what was done", b.disk("a.txt") == "a.txt: one foo, two foo\n" &&
              b.disk("b.txt") == "a git pull put foo here\n" && b.contents.trouble().empty());
    }
    {   // A name in the code: all of its places, or none
        const auto edits = [](const std::vector<core::FileHits>& hits, const core::Finder& f, const std::string& with) {
            std::vector<choices::FileEdits> all;
            for (const auto& h : hits) all.push_back({h.path, h.text, core::plan_file(h, f, with)});
            return all;
        };
        Bench b(root);
        auto& tab = b.open("b.txt");
        tab.text += "typed foo\n";
        tab.dirty = true;
        const auto hits = b.search();
        check("rename: in a tab with unsaved text, and in the others' files", choices::rename_symbol(b.j, b.desk, "foo", "bar", edits(hits, *b.finder, "bar")) &&
              tab.text == "b.txt: one bar, two bar\ntyped bar\n" && tab.dirty && b.disk("b.txt") == "b.txt: one foo, two foo\n" && b.disk("c.txt") == "c.txt: one bar, two bar\n" &&
              b.contents.left_unsaved() == 1, tab.text);
        check("rename: is one step, with a name", b.j.size() == 1 && b.j.undo_label() == "Rename “foo” to “bar” in 3 Files", b.j.undo_label());
        b.j.undo();
        check("rename: and one undo", tab.text == "b.txt: one foo, two foo\ntyped foo\n" && b.disk("a.txt") == "a.txt: one foo, two foo\n" && b.disk("c.txt") == "c.txt: one foo, two foo\n");

        spill(b.w / "c.txt", "a git pull put foo here\n");   // the last one: the others are done by then
        const bool kept = choices::rename_symbol(b.j, b.desk, "foo", "baz", edits(hits, *b.finder, "baz"));
        check("rename: one that has changed, and none is done", !kept && b.disk("a.txt") == "a.txt: one foo, two foo\n" && tab.text == "b.txt: one foo, two foo\ntyped foo\n" &&
              b.disk("c.txt") == "a git pull put foo here\n", b.disk("a.txt") + tab.text);
        const auto why = b.contents.trouble();
        check("rename: and it says which", why == "“c.txt”: It has changed since, so it was left alone.", why);
        check("rename: that is no step, and no stray write", !b.j.can_undo() && b.contents.strays() == 0);
    }
    {   // One changed between the replace and the undo
        Bench b(root);
        b.replace(b.search(), "bar");
        spill(b.w / "b.txt", "written since\n");
        b.j.undo();
        const auto why = b.contents.trouble();
        check("undo: a file written since is left alone, and named", b.disk("b.txt") == "written since\n" &&
              b.disk("a.txt") == "a.txt: one foo, two foo\n" && why.find("“b.txt”") != std::string::npos, why);
        spill(b.w / "b.txt", "b.txt: one foo, two foo\n");
        b.j.redo();
        check("undo: redo does the rest again", b.disk("a.txt") == "a.txt: one bar, two bar\n");
    }
    {   // Refused by the disk
        Bench b(root);
        fs::permissions(b.w / "b.txt", fs::perms(0444));
        if (::access(b.at("b.txt").c_str(), W_OK) == 0) skip("read-only: left alone and named", "running as root");
        else {
            b.replace(b.search(), "bar");
            const auto why = b.contents.trouble();
            check("read-only: left alone and named", b.disk("b.txt") == "b.txt: one foo, two foo\n" &&
                  b.disk("a.txt") == "a.txt: one bar, two bar\n" && why.find("read-only") != std::string::npos, why);
        }
    }
    {   // Encodings and line endings go back as they came
        Bench b(root);
        spill(b.w / "a.txt", "caf\xE9 foo\r\nfoo\r\n");
        spill(b.w / "b.txt", "\xEF\xBB\xBF" "foo\r\nfoo\nfoo");
        const auto hits = b.search();
        b.replace(hits, "thé");
        check("bytes: Windows-1252 and CRLF kept", b.disk("a.txt") == "caf\xE9 th\xE9\r\nth\xE9\r\n");
        check("bytes: BOM and mixed endings kept", b.disk("b.txt") == "\xEF\xBB\xBF" "thé\r\nthé\nthé");
        b.j.undo();
        check("bytes: undo is byte for byte", b.disk("a.txt") == "caf\xE9 foo\r\nfoo\r\n" && b.disk("b.txt") == "\xEF\xBB\xBF" "foo\r\nfoo\nfoo");
        b.replace(b.search(), "→");
        check("bytes: a letter the encoding lacks: left alone and said", b.disk("a.txt") == "caf\xE9 foo\r\nfoo\r\n" && !b.contents.trouble().empty());
    }
    {   // An open tab with nothing unsaved: the tab and the disk together
        Bench b(root);
        auto& t = b.open("a.txt");
        b.replace(b.search(), "bar");
        check("tab: changes with its file", t.text == "a.txt: one bar, two bar\n" && b.disk("a.txt") == t.text && !t.dirty);
        core::Stamp now;
        std::string why;
        check("tab: and can be saved without a question",
              core::write_text_file(b.at("a.txt"), t.text, t.format, &t.stamp, now, why) == core::Save::Ok, why);
        b.j.undo();
        check("tab: so does undo", t.text == "a.txt: one foo, two foo\n" && b.disk("a.txt") == t.text && !t.dirty && b.contents.left_unsaved() == 0);
    }
    {   // An open tab whose file changed on the disk behind it
        Bench b(root);
        auto& t = b.open("a.txt");
        const auto hits = b.search();
        spill(b.w / "a.txt", "somebody else's\n");
        b.replace(hits, "bar");
        check("tab: its file changed underneath: neither is touched", b.disk("a.txt") == "somebody else's\n" &&
              t.text == "a.txt: one foo, two foo\n" && b.contents.trouble().find("“a.txt”") != std::string::npos);
    }
    {   // Unsaved text
        Bench b(root);
        auto& t = b.open("a.txt");
        t.text += "typed foo\n";
        t.dirty = true;
        b.replace(b.search(), "bar");
        check("unsaved: the tab changes, typing and all", t.text == "a.txt: one bar, two bar\ntyped bar\n" && t.dirty);
        check("unsaved: the disk does not", b.disk("a.txt") == "a.txt: one foo, two foo\n" && b.contents.left_unsaved() == 1);
        b.j.undo();
        check("unsaved: undo", t.text == "a.txt: one foo, two foo\ntyped foo\n" && t.dirty && b.disk("a.txt") == "a.txt: one foo, two foo\n");
        b.j.redo();
        core::Stamp now;
        std::string why;
        core::write_text_file(b.at("a.txt"), t.text, t.format, &t.stamp, now, why);   // Ctrl+S
        t.stamp = now;
        t.dirty = false;
        b.j.undo();
        check("unsaved: saved since, undo does both", t.text == "a.txt: one foo, two foo\ntyped foo\n" && b.disk("a.txt") == t.text && !t.dirty);
        b.j.redo();
        t.text += "and more\n";
        t.dirty = true;
        const auto had = t.text;
        b.contents.trouble();
        b.j.undo();
        check("unsaved: typed in since, undo leaves it alone and says so", t.text == had && t.dirty &&
              b.contents.trouble().find("“a.txt”") != std::string::npos && b.disk("b.txt") == "b.txt: one foo, two foo\n");
    }
    {   // Typed in between the search and the replace
        Bench b(root);
        auto& t = b.open("a.txt");
        const auto hits = b.search();
        t.text = "all new foo\n";
        t.dirty = true;
        b.replace(hits, "bar");
        check("typed since the search: left alone", t.text == "all new foo\n" && b.disk("a.txt") == "a.txt: one foo, two foo\n" &&
              !b.contents.trouble().empty());
    }
    {   // Ctrl+Z in the text went back over the replace first
        Bench b(root);
        auto& t = b.open("a.txt");
        b.replace(b.search(), "bar");
        t.text = "a.txt: one foo, two foo\n";
        t.dirty = true;
        b.j.undo();
        check("text undone first: the file follows", b.disk("a.txt") == t.text && !t.dirty && b.contents.trouble().empty());
    }
    {   // ...but a file that was only ever changed in its tab is not written for you
        Bench b(root);
        auto& t = b.open("a.txt");
        t.text += "typed foo\n";
        t.dirty = true;
        b.replace(b.search(), "bar");
        t.text = "a.txt: one foo, two foo\ntyped foo\n";
        b.j.undo();
        check("text undone first: unsaved text stays unsaved", t.dirty && b.disk("a.txt") == "a.txt: one foo, two foo\n");
    }
    {   // With renames in the same list
        Bench b(root);
        b.replace(b.search(), "bar");
        choices::rename(b.j, b.desk, b.at("a.txt"), b.at("z.txt"));
        b.j.undo();
        b.j.undo();
        check("with a rename: undone in order", b.disk("a.txt") == "a.txt: one foo, two foo\n" && !fs::exists(b.w / "z.txt") && b.contents.trouble().empty());
    }
    fs::remove_all(root);
}
