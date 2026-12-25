#include "Watched.hpp"
#include "core/Choices.hpp"
#include "core/Git.hpp"
#include "core/Preview.hpp"
#include "core/Trail.hpp"
#include "core/Workspace.hpp"
#include "json.hpp"
#include "selftest.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

// A name in the code: what a server is asked, and what is believed of its answers. A
// rename writes files, so the last part does one on a small project, with the real
// clangd, and builds it before and after.

namespace choices = naomi::core::choices;
namespace fs = std::filesystem;
using nlohmann::json;
using Wish = core::Lsp::Wish;
using U = core::Units;

namespace {

void spill(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}
std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
json range(int l1, int c1, int l2, int c2) { return {{"start", {{"line", l1}, {"character", c1}}}, {"end", {{"line", l2}, {"character", c2}}}}; }

// "a.cpp:2:5 b.hpp:1:1", and each with what is there
std::string told(const core::Lsp::Answer& a) {
    std::string out = a.ok ? "" : "no: " + a.words;
    for (const auto& f : a.files)
        for (const auto& h : f.hits) out += f.shown + ":" + std::to_string(h.line) + ":" + std::to_string(h.column) + "=" + h.was + " ";
    return out;
}

void test_answers(const fs::path& dir) {
    const std::string odd = "é😀 x\ny\n";
    check("ask: a place, in each way of counting", core::server_place(odd, 3, U::Utf8) == "0:7" && core::server_place(odd, 3, U::Utf16) == "0:4" && core::server_place(odd, 3, U::Utf32) == "0:3");
    check("ask: the start and the end of a line, and past everything", core::server_place(odd, 0, U::Utf8) == "0:0" && core::server_place(odd, 4, U::Utf8) == "0:8" &&
                                                                          core::server_place(odd, 5, U::Utf8) == "1:0" && core::server_place(odd, 99, U::Utf8) == "2:0" && core::server_place("", 5, U::Utf8) == "0:0");

    const std::string open = (dir / "src/open.cpp").string(), disk = (dir / "src/disk.cpp").string();
    spill(open, "this is not what the tab has\n");
    spill(disk, "\xEF\xBB\xBFint é = foo;\r\nfoo();\r\n");   // a BOM and CRLF
    const std::string text = "int foo = 1;\nreturn foo + foo2;\n";
    const core::TextOf texts = [&](const std::string& p) { return p == open ? &text : nullptr; };
    const auto place = [&](const std::string& p, json r) { return json{{"uri", core::file_uri(p)}, {"range", std::move(r)}}; };
    const auto ask = [&](Wish w, const json& result) {
        return core::answer_in(json{{"id", 1}, {"result", result}}.dump(), {w, open, 4, "foo", "bar"}, U::Utf8, dir.string(), texts);
    };
    auto a = ask(Wish::Uses, json::array({place(open, range(1, 7, 1, 10)), place(disk, range(1, 0, 1, 3)), place(open, range(0, 4, 0, 7)), place(open, range(0, 4, 0, 7))}));
    check("uses: by file and in order, an open one as its tab has it", told(a) == "src/disk.cpp:2:1=foo src/open.cpp:1:5=foo src/open.cpp:2:8=foo ", told(a));
    check("uses: with the rest of the line", a.ok && a.files[1].hits[1].before == "return " && a.files[1].hits[1].after == " + foo2;" && a.files[1].hits[1].length == 3);
    a = ask(Wish::Uses, json::array({place("/no/such.cpp", range(0, 0, 0, 1)), place(open, range(0, 4, 0, 7))}));
    check("uses: a file that can't be read is counted", a.ok && a.unread == 1 && a.files.size() == 1);
    a = ask(Wish::Definition, place(open, range(0, 4, 0, 7)));
    check("definition: a bare place", told(a) == "src/open.cpp:1:5=foo ", told(a));
    a = ask(Wish::Definition, json::array({{{"targetUri", core::file_uri(open)}, {"targetRange", range(0, 0, 0, 12)}, {"targetSelectionRange", range(0, 4, 0, 7)}}}));
    check("definition: a link", told(a) == "src/open.cpp:1:5=foo ", told(a));
    check("definition: none", ask(Wish::Definition, nullptr).ok && ask(Wish::Definition, json::array()).files.empty());
    a = ask(Wish::Definition, place(disk, range(0, 0, 0, 0)));
    check("definition: an #include, which is a file and no name", a.files.size() == 1 && a.files[0].hits.size() == 1 && a.files[0].hits[0].line == 1);

    check("hover: words in each shape", ask(Wish::Hover, {{"contents", "x"}}).words == "x" && ask(Wish::Hover, {{"contents", {{"kind", "plaintext"}, {"value", "y\n"}}}}).words == "y" &&
                                            ask(Wish::Hover, {{"contents", {"a", {{"language", "cpp"}, {"value", "b"}}}}}).words == "a\n\nb");
    check("hover: nothing is an answer", ask(Wish::Hover, nullptr).ok && ask(Wish::Hover, nullptr).words.empty());
    std::string much;
    for (int i = 0; i < 3000; ++i) much += "é";
    check("hover: never without an end, nor cut inside a letter", ask(Wish::Hover, {{"contents", much}}).words.size() < 2100 && core::valid_utf8(ask(Wish::Hover, {{"contents", much}}).words));
    a = ask(Wish::Name, range(0, 4, 0, 7));
    check("name: where it is", a.ok && a.from == 4 && a.to == 7);
    check("name: with a word for it, too", ask(Wish::Name, {{"range", range(0, 4, 0, 7)}, {"placeholder", "foo"}}).to == 7);
    check("name: none here", !ask(Wish::Name, nullptr).ok);
    a = core::answer_in(R"({"id":1,"error":{"code":-32001,"message":"Cannot rename symbol: there is no symbol at the given location"}})", {Wish::Name, open, 0, {}, {}}, U::Utf8, "", texts);
    check("name: why not", !a.ok && a.words == "There is no symbol at the given location", a.words);

    // ── what a rename may do ───────────────────────────────────────────────
    const auto edit = [&](json r, const std::string& now = "bar") { return json{{"range", std::move(r)}, {"newText", now}}; };
    const auto rename = [&](const std::map<std::string, json>& files) {
        json changes = json::object();
        for (const auto& [p, edits] : files) changes[core::file_uri(p)] = edits;
        return ask(Wish::Rename, {{"changes", changes}});
    };
    a = rename({{open, {edit(range(1, 7, 1, 10)), edit(range(0, 4, 0, 7))}}, {disk, {edit(range(0, 9, 0, 12)), edit(range(1, 0, 1, 3))}}});
    check("rename: in both files, past a letter of two bytes, a BOM and CRLF", told(a) == "src/disk.cpp:1:9=foo src/disk.cpp:2:1=foo src/open.cpp:1:5=foo src/open.cpp:2:8=foo ", told(a));
    check("rename: the text it is for is stamped", a.ok && a.files[1].text == core::stamp_of(text));
    const auto refused = [&](const char* what, const core::Lsp::Answer& r) { check(std::string("rename refused: ") + what, !r.ok && r.files.empty() && !r.words.empty(), told(r)); };
    refused("one place that is off by a letter", rename({{open, {edit(range(0, 4, 0, 7)), edit(range(1, 8, 1, 11))}}}));
    refused("a part of a longer name", rename({{open, {edit(range(1, 13, 1, 16))}}}));
    refused("a place outside the text", rename({{open, {edit(range(0, 4, 0, 7)), edit(range(77, 0, 77, 3))}}}));
    refused("a file that isn't there", rename({{open, {edit(range(0, 4, 0, 7))}}, {"/no/such.cpp", {edit(range(0, 0, 0, 3))}}}));
    refused("other words than the new name", rename({{open, {edit(range(0, 4, 0, 7)), edit(range(1, 7, 1, 10), "baz")}}}));
    refused("no change", rename({}));
    refused("nothing at all", ask(Wish::Rename, nullptr));
    refused("something that is no file", ask(Wish::Rename, {{"changes", {{"untitled:1", {edit(range(0, 4, 0, 7))}}}}}));
    refused("edits that are no edits", ask(Wish::Rename, {{"changes", {{core::file_uri(open), {1, "x", nullptr}}}}}));
    const json doc = {{"textDocument", {{"uri", core::file_uri(open)}, {"version", 3}}}, {"edits", {edit(range(0, 4, 0, 7))}}};
    check("rename: said the other way", told(ask(Wish::Rename, {{"documentChanges", {doc}}})) == "src/open.cpp:1:5=foo ");
    refused("a file to be renamed with it", ask(Wish::Rename, {{"documentChanges", {doc, {{"kind", "rename"}, {"oldUri", core::file_uri(open)}, {"newUri", core::file_uri(disk)}}}}}));

    for (const std::string bad : {"", "[]", "{}", "{\"result\"", "{\"result\":5}", "{\"result\":[1,null,{\"uri\":3}]}", "{\"result\":{\"changes\":[]}}", "{\"error\":7}"})
        for (const auto w : {Wish::Hover, Wish::Definition, Wish::Uses, Wish::Name, Wish::Rename})
            if (!core::answer_in(bad, {w, open, 4, "foo", "bar"}, U::Utf8, "", texts).files.empty()) check("answers: nonsense is nothing: " + bad, false);
    check("answers: nonsense is nothing", true);
}

void test_trail() {
    core::Trail t;
    using P = core::Trail::Place;
    const P a{"/a", 1, 2}, b{"/b", 5, 1}, c{"/c", 9, 3};
    check("back: nowhere at the start", !t.back(a) && !t.forward(a));
    t.leave(a);
    t.leave(b);
    check("back: step by step", t.back(c) == b && t.back(b) == a && !t.back(a));
    check("back: and forward again", t.forward(a) == b && t.forward(b) == c && !t.forward(c));
    t.back(c);
    t.leave(b);
    check("back: after another jump there is no forward", !t.forward(c) && t.back(c) == b);
    core::Trail u;
    u.leave(a);
    u.leave({"/a", 1, 9});
    u.leave({"", 3, 1});
    check("back: a line once, and nothing without a name", u.back(c)->column == 9 && !u.back(a));
    u.leave(a);
    u.moved("/a", "/z");
    check("back: a renamed file is followed", u.back(c)->path == "/z");
    for (int i = 0; i < 500; ++i) u.leave({"/a", i, 1});
    int n = 0;
    while (u.back({"/x", ++n, 1})) {}
    check("back: not without an end", n == 101, std::to_string(n));
}

void test_index(const fs::path& dir) {
    const fs::path p = dir / "repo";
    fs::create_directories(p / ".git");
    spill(p / "build/compile_commands.json", "[]");
    spill(p / "src/a.cpp", "");
    const auto flags = core::flags_file(p / "src/a.cpp");
    check("index: where it is kept", core::project_root(flags) == p && core::index_folder(flags) == p / ".cache/clangd", core::index_folder(flags));
    check("index: none without a compile_commands.json", core::index_folder(p / "compile_flags.txt").empty() && core::index_folder("").empty() && core::project_root("").empty());
    spill(p / ".gitignore", "build/\n");
    core::hide_from_git(core::index_folder(flags));
    check("index: kept from git by a file of its own", slurp(p / ".cache/clangd/.gitignore").ends_with("\n*\n") && slurp(p / ".gitignore") == "build/\n");
    spill(p / ".cache/clangd/.gitignore", "mine\n");
    core::hide_from_git(core::index_folder(flags));
    check("index: one that is there stays", slurp(p / ".cache/clangd/.gitignore") == "mine\n");
    fs::create_directories(dir / "loose");
    core::hide_from_git((dir / "loose/.cache/clangd").string());
    core::hide_from_git("");
    check("index: nothing is made where there is no repository", !fs::exists(dir / "loose/.cache"));
    check("index: the tree leaves it out", core::hidden_entry(".cache", true, false) && !core::hidden_entry(".cache", true, true) && !core::hidden_entry(".cache", false, false));

    const auto& files = core::server_for("cpp")->files;
    const auto now = fs::file_time_type::clock::now();
    const auto at = [&](const char* n, std::chrono::seconds s) { spill(p / n, ""); fs::last_write_time(p / n, now + s); };
    at("src/a.cpp", -60s);
    at("src/b.hpp", -60s);
    at("notes.md", 60s);
    at("build/gen.cpp", 60s);
    check("written since: none, or none that counts", !core::written_since(p, files, now, {}));
    at("src/b.hpp", 60s);
    check("written since: a header", core::written_since(p, files, now, {}));
    check("written since: not one the server is told of", !core::written_since(p, files, now, {(p / "src/b.hpp").string()}));
}

void test_asking() {
    Watched w("slow");
    const std::string file = "/tmp/a.cpp";
    w.lsp->show(file, "cpp", 7, "é x\n\nname\n");
    const int id = w.lsp->ask({Wish::Hover, file, 5, {}, {}});
    const auto a = w.answer(id);
    check("asking: the place and the text it was asked about", a && a->ok && a->words == "asked 2:0" && a->version == 7 && a->path == file, a ? a->words : "nothing");
    w.answered = 0;
    int last = 0;
    const auto t = Clock::now();
    for (int i = 0; i < 100; ++i) last = w.lsp->ask({Wish::Hover, file, i % 5, {}, {}});
    const auto took = Clock::now() - t;
    const auto b = w.answer(last);
    check("asking: a hundred, and only the last matters", b && b->words == "asked 1:0" && w.answered <= 3 && took < 200ms, std::to_string(w.answered) + " answers");
    const auto c = w.answer(w.lsp->ask({Wish::Definition, file, 0, {}, {}}));
    check("asking: what it can't do is said", c && !c->ok && !c->words.empty());
    const auto d = w.answer(w.lsp->ask({Wish::Hover, "/tmp/other.cpp", 0, {}, {}}));
    check("asking: about a file it doesn't have", d && !d->ok);
}

// ── The real one ───────────────────────────────────────────────────────────

core::Command clangd() {
    const auto& s = *core::server_for("cpp");
    core::Command c;
    c.args = {core::find_program(s.program)};
    c.args.insert(c.args.end(), s.args.begin(), s.args.end());
    return c;
}

void test_real(const fs::path& dir) {
    if (core::find_program("clangd").empty()) { skip("names: the real clangd", "it isn't installed"); return; }
    const fs::path p = dir / "real é";
    const std::map<std::string, std::string> files = {
        {"src/shape.hpp", "#pragma once\n/// How big it is.\nint area(int wide, int high);\nstruct Shape { Shape(); ~Shape(); int area() const; int wide = 2; };\n"},
        {"src/shape.cpp", "#include \"shape.hpp\"\r\nint area(int wide, int high) { return wide * high; }\r\nShape::Shape() {}\r\nShape::~Shape() {}\r\nint Shape::area() const { return ::area(wide, wide); }\r\n"},
        {"src/use.cpp", "#include \"shape.hpp\"\n// area is used here\nint use() { Shape s; /* é😀 */ return area(s.area(), 3); }\n"},
        {"src/main.cpp", "#include \"shape.hpp\"\nint use();\n#define TWICE(x) area(x, x)\nint main() { return area(1, use()) + TWICE(2) == 16 ? 0 : 1; }\n"},
    };
    json commands = json::array();
    for (const auto& [name, text] : files) {
        spill(p / name, text);
        if (name.ends_with(".cpp")) commands.push_back({{"directory", p.string()}, {"file", (p / name).string()}, {"arguments", {"c++", "-std=c++17", "-c", (p / name).string()}}});
    }
    spill(p / "build/compile_commands.json", commands.dump());
    const std::string main = (p / "src/main.cpp").string(), text = files.at("src/main.cpp");
    const auto at = [](const std::string& t, const std::string& what) { return static_cast<int>(t.find(what)); };   // these are ASCII up to there
    const auto builds = [&] {
        core::Command c;
        c.args = {"c++", "-std=c++17", "-o", (p / "out").string()};
        for (const auto& [name, _] : files) if (name.ends_with(".cpp")) c.args.push_back((p / name).string());
        return core::run(c).ok() && core::run({{(p / "out").string()}}).ok();
    };
    check("names: the project builds and runs", builds());

    auto w = std::make_unique<Watched>(clangd(), 20s);
    w->lsp->show(main, "cpp", 1, text);
    check("names: the whole project is read", w->indexed());
    const int here = at(text, "area(1");
    auto a = w->answer(w->lsp->ask({Wish::Hover, main, here, {}, {}}), 60s);
    check("names: what it is, with its comment", a && a->words.find("int area(int wide, int high)") != std::string::npos && a->from == here && a->to == here + 4, a ? a->words : "nothing");
    a = w->answer(w->lsp->ask({Wish::Definition, main, here, {}, {}}), 60s);
    check("names: defined in a file that isn't open", a && a->files.size() == 1 && a->files[0].path == p / "src/shape.cpp" && a->files[0].hits[0].line == 2, a ? told(*a) : "nothing");
    a = w->answer(w->lsp->ask({Wish::Uses, main, here, {}, {}}), 60s);
    std::size_t n = 0;
    if (a) for (const auto& f : a->files) n += f.hits.size();
    check("names: used in all four files, and not its namesake", a && a->files.size() == 4 && n == 6, a ? told(*a) : "nothing");
    a = w->answer(w->lsp->ask({Wish::Name, main, here, {}, {}}), 60s);
    check("names: can be renamed", a && a->ok && a->from == here && a->to == here + 4, a ? a->words : "nothing");
    a = w->answer(w->lsp->ask({Wish::Rename, main, here, "area", "int"}), 60s);
    check("names: not to a word of the language", a && !a->ok, a ? a->words : "nothing");

    // The files, through the journal, as the app does it
    core::Settings settings;
    core::Files trash{[](const std::string&, std::string&, std::string& why) { why = "No Trash."; return false; }};
    core::Contents contents;
    core::Languages languages;
    core::DebugPlan plan;
    core::Desk desk{settings, trash, contents, languages, plan};
    core::Choices j{desk};
    contents.set_door([&] { return j.open(); });
    const auto rename = [&](const core::Lsp::Answer& r, const std::string& was, const std::string& now) {
        std::vector<choices::FileEdits> all;
        for (const auto& f : r.files) {
            all.push_back({f.path, f.text, {}});
            for (const auto& h : f.hits) all.back().edits.push_back({h.at, h.was, now});
        }
        return choices::rename_symbol(j, desk, was, now, std::move(all));
    };
    a = w->answer(w->lsp->ask({Wish::Rename, main, here, "area", "surface"}), 60s);
    check("names: renamed in all four", a && a->ok && a->files.size() == 4 && rename(*a, "area", "surface"), a ? told(*a) : "nothing");
    check("names: its namesake, the comment and CRLF stay", slurp(p / "src/use.cpp") == "#include \"shape.hpp\"\n// area is used here\nint use() { Shape s; /* é😀 */ return surface(s.area(), 3); }\n" &&
                                                                slurp(p / "src/shape.cpp").find("{ return ::surface(wide, wide); }\r\n") != std::string::npos, slurp(p / "src/use.cpp"));
    // clangd says nothing of the macro. Shell::look_for_rest is there for that.
    check("names: one in a macro is left", slurp(main).find("#define TWICE(x) area(x, x)") != std::string::npos);

    // Now the files it isn't told of have changed under it: Naomi starts it afresh for that.
    check("names: that it has to read again is noticed", core::written_since(p, core::server_for("cpp")->files, fs::last_write_time(p / "build/compile_commands.json"), {main}));
    std::string mended = slurp(main);
    mended.replace(mended.find("area(x, x)"), 4, "surface");
    spill(main, mended);
    check("names: with the macro put right it builds", builds());
    w = std::make_unique<Watched>(clangd(), 20s);
    w->lsp->show(main, "cpp", 2, mended);
    w->indexed();
    const int there = at(mended, "surface(1");
    a = w->answer(w->lsp->ask({Wish::Rename, main, there, "surface", "space"}), 60s);
    check("names: renamed again, none forgotten", a && a->ok && a->files.size() == 4 && rename(*a, "surface", "space") && slurp(p / "src/use.cpp").find("return space(s.area(), 3)") != std::string::npos,
          a ? told(*a) : "nothing");
    j.undo();
    check("names: undone, and it builds", slurp(main) == mended && builds());
    j.undo();
    check("names: main.cpp was changed since, and is left alone", slurp(main) == mended && slurp(p / "src/use.cpp") == files.at("src/use.cpp") && slurp(p / "src/shape.cpp") == files.at("src/shape.cpp"));
    check("names: no stray write", contents.strays() == 0);

    // A type: its constructor and destructor go with it.
    for (const auto& [name, t] : files) spill(p / name, t);
    w = std::make_unique<Watched>(clangd(), 20s);
    const std::string use = (p / "src/use.cpp").string(), used = files.at("src/use.cpp");
    w->lsp->show(use, "cpp", 3, used);
    w->indexed();
    a = w->answer(w->lsp->ask({Wish::Rename, use, at(used, "Shape s"), "Shape", "Form"}), 60s);
    check("names: a type, with all that is called after it", a && a->ok && rename(*a, "Shape", "Form") && builds() && slurp(p / "src/shape.cpp").find("Form::~Form() {}") != std::string::npos,
          a ? told(*a) : "nothing");
    check("names: the index is where it was expected", fs::exists(p / ".cache/clangd/index"));
}

}  // namespace

void test_names() {
    const auto dir = fs::canonical(fs::temp_directory_path()) / ("naomi-names-" + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    test_answers(dir);
    test_trail();
    test_index(dir);
    test_asking();
    test_real(dir);
    fs::remove_all(dir);
}
