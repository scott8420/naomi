#include "Watched.hpp"
#include "core/Preview.hpp"
#include "json.hpp"
#include "selftest.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// Go, shell scripts and Python: what their servers do another way than clangd, first
// from messages as they send them, then with the real ones, if they are here.

namespace fs = std::filesystem;
using nlohmann::json;
using Wish = core::Lsp::Wish;
using U = core::Units;
using core::Offer;
using core::OfferKind;

namespace {

void spill(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
json range(int l1, int c1, int l2, int c2) { return {{"start", {{"line", l1}, {"character", c1}}}, {"end", {{"line", l2}, {"character", c2}}}}; }
int chars(const std::string& s) { return static_cast<int>(std::count_if(s.begin(), s.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; })); }
int place(const std::string& text, const std::string& what, int into = 0) { return chars(text.substr(0, text.find(what))) + into; }
std::string places(const std::vector<core::FileHits>& files) {
    std::string out;
    for (const auto& f : files) for (const auto& h : f.hits) out += fs::path(f.path).filename().string() + ":" + std::to_string(h.line) + ":" + h.was + " ";
    return out;
}

// ── Without a server ───────────────────────────────────────────────────────

void test_rows() {
    const auto id = [](const char* language) { const auto* s = core::server_for(language); return s ? s->id : ""; };
    check("languages: who knows what", id("go") == "gopls" && id("sh") == "bash" && id("python") == "pylsp" && id("python3") == "pylsp" && id("cpp") == "clangd");
    check("languages: in words", core::known_languages() == "C and C++, Go, shell scripts and Python", core::known_languages());
    std::string odd;
    for (const auto& s : core::servers()) {
        const auto& n = s.needs;
        if (!n.program.empty() && (n.fedora.empty() || n.debian.empty() || n.arch.empty())) odd += s.id + " ";
        if (s.flags != (s.id == "clangd")) odd += s.id + " ";
    }
    check("languages: what one needs, and what installs that", odd.empty(), odd);
    check("languages: only clangd is told how to compile", core::guessed_command(*core::server_for("go"), "go", "/x/a.go").empty());
    check("languages: their names in LSP", core::lsp_language("sh", "/a") == "shellscript" && core::lsp_language("python3", "/a.py") == "python" && core::lsp_language("go", "/a.go") == "go");
}

void test_needs(const fs::path& dir) {
    const auto& py = *core::server_for("python");
    const auto program = [&](const std::string& name, const std::string& text) {
        spill(dir / name, text);
        fs::permissions(dir / name, fs::perms::owner_all);
        return (dir / name).string();
    };
    // Its own Python is asked. These two stand in for one, and answer.
    const auto has = program("python-has", "#!/bin/sh\nexit 0\n"), lacks = program("python-lacks", "#!/bin/sh\nexit 9\n");
    check("needs: asked of the Python the server runs in", core::has_needs(py, program("pylsp1", "#!" + has + " -sP\n")) && !core::has_needs(py, program("pylsp2", "#!" + lacks + " -sP\n")));
    check("needs: also behind a space, as Debian writes it", core::has_needs(py, program("pylsp3", "#! " + has + "\n")) && !core::has_needs(py, program("pylsp4", "#! " + lacks + "\n")));
    check("needs: clangd needs nothing", core::has_needs(*core::server_for("cpp"), "/no/such"));
    core::Server none = *core::server_for("sh");
    none.needs.program = "naomi-no-such-program";
    check("needs: else it is looked for", !core::has_needs(none, "/bin/sh"));
}

void test_changes(const fs::path& dir) {
    const auto d = dir / "changes";
    spill(d / "a.go", "a");
    spill(d / "b.go", "b");
    spill(d / "go.mod", "m");
    spill(d / "c.txt", "c");
    const auto& files = core::server_for("go")->files;
    const auto before = core::files_written(d.string(), files);
    check("changes: its files, and no others", before.size() == 3 && before.contains((d / "go.mod").string()));
    check("changes: none", core::changes(before, core::files_written(d.string(), files)).empty());
    fs::remove(d / "a.go");
    spill(d / "sub/n.go", "n");
    fs::last_write_time(d / "b.go", fs::file_time_type::clock::now() + 5s);
    const auto got = core::changes(before, core::files_written(d.string(), files));
    using W = core::Change::What;
    check("changes: new, written and gone", got == std::vector<core::Change>{{(d / "b.go").string(), W::Written}, {(d / "sub/n.go").string(), W::New}, {(d / "a.go").string(), W::Gone}});
    check("changes: no folder is no files", core::files_written("", files).empty());
}

void test_when() {
    const auto& sh = *core::server_for("sh");
    const auto when = [&](const std::string& before) {
        const auto w = core::wanted_at(before, sh.leads, sh.letters);
        return w ? std::to_string(w->length) + (w->now ? " now" : "") : "no";
    };
    const std::vector<std::pair<std::string, std::string>> all = {
        {"$", "0 now"}, {"echo ${", "0 now"}, {"echo \"a $H", "1 now"}, {"echo '$", "0"}, {"echo '${H", "1"}, {"echo \"it's $", "0 now"}, {"echo 'a' $", "0 now"}, {"echo \\$", "0"},
        {"systemd-ana", "11 now"}, {"gi", "2"}, {"git-", "4 now"}, {"ls -", "no"}, {"ls --all", "no"}, {"{", "0"}, {"a.", "0"}, {"$((1", "no"}};
    std::string odd;
    for (const auto& [before, want] : all) if (when(before) != want) odd += "[" + before + "] " + when(before) + ", not " + want + "  ";
    check("shell: when it is a moment for names, and never for options", odd.empty(), odd);
    check("shell: the last part of a command's name", core::fits("systemd-analyze", "analyze") == 2 && core::fits("systemd-analyze", "sa") == 2);

    Offer f;
    f.kind = OfferKind::Function;
    f.name = f.put = "getcwd";
    f.more = "()";
    check("python: no brackets where it is only imported", core::taken(f, "from os import ", "").put == "getcwd" && core::taken(f, "    import os.", "").put == "getcwd" && core::taken(f, "x = os.", "").put == "getcwd()");
}

// What one offer does to a Go file, or "refused".
std::string imported(const std::string& text, const json& edits) {
    const int at = chars(text);
    core::Lsp::Question q{Wish::Offers, "/x/a.go", at, {}, {}, at - 3};
    const int line = static_cast<int>(std::count(text.begin(), text.end(), '\n'));
    const json item = {{"label", "strings"}, {"kind", 9}, {"textEdit", {{"newText", "strings"}, {"range", range(line, 1, line, 4)}}}, {"additionalTextEdits", edits}};
    const auto o = core::answer_in(json{{"id", 1}, {"result", {item}}}.dump(), q, U::Utf8, "", [&](const std::string&) { return &text; }).offers;
    if (o.size() != 1) return "refused";
    std::string out = text;   // ASCII here
    out.replace(static_cast<std::size_t>(o[0].adds_at), static_cast<std::size_t>(o[0].adds_over), o[0].adds);
    return "[" + o[0].adds_what + "]" + out;
}

void test_imports() {
    const auto edit = [](const char* put, json r) { return json{{"newText", put}, {"range", std::move(r)}}; };
    const auto is = [](const char* what, const std::string& got, const std::string& want) { check(std::string("import: ") + what, got == want, got); };
    // As gopls 0.23 and 0.25 send them.
    is("the first one", imported("package main\n\nfunc f() {\n\tstr", json::array({edit("in\n\nimport \"str", range(0, 10, 0, 10)), edit("gs\"", range(0, 12, 0, 12))})), "[import \"strings\"]package main\n\nimport \"strings\"\n\nfunc f() {\n\tstr");
    is("the first one, whole", imported("package main\n\nfunc f() {\n\tstr", json::array({edit("\n\nimport \"strings\"", range(0, 12, 0, 12))})), "[import \"strings\"]package main\n\nimport \"strings\"\n\nfunc f() {\n\tstr");
    is("in letters here and there", imported("package main\n\nimport (\n\t\"fmt\"\n\t\"os\"\n)\n\nfunc f() {\n\tstr", json::array({edit("s\"\n\t\"string", range(4, 3, 4, 3))})),
       "[import \"strings\"]package main\n\nimport (\n\t\"fmt\"\n\t\"os\"\n\t\"strings\"\n)\n\nfunc f() {\n\tstr");
    is("a second one, so they get brackets", imported("package main\n\nimport \"fmt\"\n\nfunc f() {\n\tstr", json::array({edit("(\n\t", range(2, 7, 2, 7)), edit("\n\t\"strings\"\n)", range(2, 12, 2, 12))})),
       "[import \"strings\"]package main\n\nimport (\n\t\"fmt\"\n\t\"strings\"\n)\n\nfunc f() {\n\tstr");
    const std::string plain = "package main\n\nimport \"fmt\"\n\nfunc f() {\n\tstr";
    is("refused, when one goes", imported(plain, json::array({edit("import \"strings\"", range(2, 0, 2, 12))})), "refused");
    is("refused, when it is code", imported(plain, json::array({edit("\nvar x = 1", range(2, 12, 2, 12))})), "refused");
    is("refused, when it is both", imported(plain, json::array({edit("\nimport \"a\"\nfunc init() {}", range(2, 12, 2, 12))})), "refused");
    is("refused, with a call on its line", imported(plain, json::array({edit("\nimport \"a\"; f()", range(2, 12, 2, 12))})), "refused");
    is("refused, two at once", imported(plain, json::array({edit("\nimport \"a\"\nimport \"b\"", range(2, 12, 2, 12))})), "refused");
    is("refused, on the word's own line", imported(plain, json::array({edit("import \"a\"\n", range(5, 0, 5, 0))})), "refused");
    is("refused, out of order", imported(plain, json::array({edit("\nimport \"a\"", range(2, 12, 2, 12)), edit("x", range(0, 0, 0, 0))})), "refused");
    is("refused, without a place", imported(plain, json::array({{{"newText", "import \"a\"\n"}}})), "refused");
}

void test_answers(const fs::path& dir) {
    const std::string open = (dir / "a.py").string(), other = (dir / "b.py").string();
    std::string text = "def foo(x):\n    return foo, foot, é\n\nfoo(1)\n";
    spill(other, "from a import foo\r\nfoo(2)\r\n");
    const auto ask = [&](Wish w, const json& result) {
        return core::answer_in(json{{"id", 1}, {"result", result}}.dump(), {w, open, 4, "foo", "bar"}, U::Utf8, dir.string(), [&](const std::string& p) { return p == open ? &text : nullptr; });
    };
    // pylsp writes the whole file anew
    const auto whole = [&](const std::string& a, const std::string& b) {
        const auto file = [](const std::string& path, const std::string& now) {
            return json{{"textDocument", {{"uri", core::file_uri(path)}, {"version", nullptr}}}, {"edits", {{{"newText", now}, {"range", range(0, 0, 99, 0)}}}}};
        };
        return json{{"documentChanges", {file(open, a), file(other, b)}}};
    };
    const std::string renamed = "def bar(x):\n    return bar, foot, é\n\nbar(1)\n";
    auto a = ask(Wish::Rename, whole(renamed, "from a import bar\nbar(2)\n"));
    check("rename: a whole file sent anew is only its names", a.ok && places(a.files) == "a.py:1:foo a.py:2:foo a.py:4:foo b.py:1:foo b.py:2:foo ", places(a.files) + a.words);
    a = ask(Wish::Rename, whole("def bar(x):\n    return bar, foot, é\n\nfoo(1)\n", "from a import bar\nbar(2)\n"));
    check("rename: one that is left stays", a.ok && places(a.files).starts_with("a.py:1:foo a.py:2:foo b.py:1"), places(a.files));
    const auto refused = [&](const char* what, const json& r) { const auto x = ask(Wish::Rename, r); check(std::string("rename: refused, ") + what, !x.ok && x.files.empty() && !x.words.empty(), x.words); };
    refused("one letter besides", whole(renamed, "from a import bar\nbar(3)\n"));
    refused("part of another word", whole("def bar(x):\n    return bar, bart, é\n\nbar(1)\n", "from a import bar\nbar(2)\n"));
    refused("more at the end", whole(renamed + "x\n", "from a import bar\nbar(2)\n"));
    refused("less at the end", whole("def bar(x):\n", "from a import bar\nbar(2)\n"));
    refused("nothing changed", whole(text, "from a import foo\nfoo(2)\n"));
    refused("no files", json::array());

    a = ask(Wish::Definition, json::array({{{"uri", core::file_uri(open)}, {"range", range(0, 0, 1, 5)}}}));
    check("definition: of all of a function, its name", a.ok && a.files.size() == 1 && a.files[0].hits[0].line == 1 && a.files[0].hits[0].column == 5 && a.files[0].hits[0].was == "foo", places(a.files));
    a = ask(Wish::Hover, {{"contents", {{"kind", "markdown"}, {"value", "Function: **greet** - *defined on line 4*\n\n```txt\nSays **hello** to `you`.\n```\n2 * 3"}}}});
    check("hover: Markdown, without its marks", a.words == "Function: greet - defined on line 4\n\nSays **hello** to `you`.\n2 * 3", a.words);

    const auto f = core::faults_in(R"([{"message":"line too long","severity":2,"source":"pycodestyle"},{"message":"undefined","severity":1,"source":"pyflakes"}])", "text", U::Utf8);
    check("faults: how it looks is an opinion", f.size() == 2 && f[0].severity == core::Severity::Note && f[1].severity == core::Severity::Error);
}

// ── With the real ones ─────────────────────────────────────────────────────

struct Real {
    std::unique_ptr<Watched> w;
    const core::Server& s;
    std::string language;
    int version = 0;

    Real(const char* lang, const fs::path& folder) : s(*core::server_for(lang)), language(lang) {
        core::Command c;
        c.args = {core::find_program(s.program)};
        c.args.insert(c.args.end(), s.args.begin(), s.args.end());
        w = std::make_unique<Watched>(std::move(c), 20s, folder.string());
    }
    std::optional<core::Lsp::Found> show(const std::string& path, const std::string& text) {
        w->lsp->show(path, language, ++version, text);
        return w->about(version, 20s);
    }
    core::Lsp::Answer ask(core::Lsp::Question q) { return w->answer(w->lsp->ask(std::move(q)), 20s).value_or(core::Lsp::Answer{}); }
};
bool there(const char* language) {
    const auto& s = *core::server_for(language);
    const auto program = core::find_program(s.program);
    if (!program.empty() && core::has_needs(s, program)) return true;
    skip(s.id + ": the real one", program.empty() ? "it isn't installed" : s.needs.program + " isn't installed");
    return false;
}
std::string said(const std::optional<core::Lsp::Found>& f) {
    if (!f) return "nothing came";
    std::string out;
    for (const auto& x : f->faults) out += std::to_string(static_cast<int>(x.severity)) + "@" + std::to_string(x.line) + " " + x.message + "; ";
    return out;
}
const Offer* offer(const core::Lsp::Answer& a, const std::string& name) {
    const auto it = std::find_if(a.offers.begin(), a.offers.end(), [&](const Offer& o) { return o.name == name; });
    return it == a.offers.end() ? nullptr : &*it;
}

void test_go(const fs::path& dir) {
    if (!there("go")) return;
    const auto d = dir / "go";
    spill(d / "go.mod", "module example.com/x\n\ngo 1.21\n");
    const std::string file = (d / "main.go").string(), other = (d / "other.go").string();
    const std::string good = "package main\n\nimport \"fmt\"\n\n// Box is a box.\ntype Box struct{ Width int }\n\n// Grow makes it wider.\nfunc (b *Box) Grow(by int) int { b.Width += by; return b.Width }\n\n"
                             "func main() {\n\tb := Box{Width: 1}\n\tfmt.Println(\"é\", b.Grow(2))\n}\n";
    spill(file, good);
    spill(other, "package main\n\nfunc use(b *Box) int { return b.Grow(3) }\n");
    Real r("go", d);
    const auto a = r.show(file, good);
    check("gopls: nothing wrong", a && a->faults.empty(), said(a));
    const int at = place(good, "b.Grow", 3);
    auto x = r.ask({Wish::Hover, file, at, {}, {}});
    check("gopls: what it is", x.words.find("Grow(by int) int") != x.words.npos && x.words.find("Grow makes it wider.") != x.words.npos, x.words);
    x = r.ask({Wish::Definition, file, at, {}, {}});
    check("gopls: where it is defined", places(x.files) == "main.go:9:Grow ", places(x.files));
    x = r.ask({Wish::Uses, file, at, {}, {}});
    check("gopls: where it is used, in a closed file too", places(x.files) == "main.go:9:Grow main.go:13:Grow other.go:3:Grow ", places(x.files));
    x = r.ask({Wish::Name, file, at, {}, {}});
    check("gopls: it can be renamed", x.ok && x.from == at - 1 && x.to == at + 3);
    x = r.ask({Wish::Rename, file, at, "Grow", "Widen"});
    check("gopls: and where, its comment too", x.ok && places(x.files) == "main.go:8:Grow main.go:9:Grow main.go:13:Grow other.go:3:Grow ", places(x.files) + x.words);

    std::string text = good;
    text.replace(text.find("\tfmt"), 1, "\tzork()\n\t");
    const auto b = r.show(file, text);
    check("gopls: an error", b && b->faults.size() == 1 && b->faults[0].severity == core::Severity::Error && b->faults[0].from == place(text, "zork"), said(b));
    text = good;
    text.replace(text.find("\tfmt"), 1, "\tb.Gr\n\t");
    r.show(file, text);
    x = r.ask({Wish::Offers, file, place(text, "b.Gr", 4), {}, {}, place(text, "b.Gr", 2)});
    const auto* o = offer(x, "Grow");
    check("gopls: what could be written, and what it takes", o && o->more == "(by int)" && o->type == "int" && o->words == "Grow makes it wider." && core::taken(*o, "\tb.", "").put == "Grow()", o ? o->more + "|" + o->type : "not offered");
    text = good;
    text.replace(text.find("\tfmt"), 1, "\tstrings.ToUp\n\t");
    r.show(file, text);
    x = r.ask({Wish::Offers, file, place(text, "ToUp", 4), {}, {}, place(text, "ToUp")});
    o = offer(x, "ToUpper");
    check("gopls: with the import it needs", o && o->adds_what == "import \"strings\"", o ? o->adds_what : "not offered");
    if (o) {   // and what comes of it is right
        std::string now = text;
        now.replace(now.find("ToUp"), 4, "ToUpper(\"x\")");
        now.replace(static_cast<std::size_t>(o->adds_at), static_cast<std::size_t>(o->adds_over), o->adds);
        const auto c = r.show(file, now);
        check("gopls: and that is a good file", c && c->faults.size() <= 1 && said(c).find("undefined") == std::string::npos && said(c).find("expected") == std::string::npos, said(c) + now.substr(0, 60));
    }
    // A closed file that changes on the disk
    r.show(file, good);
    text = good;
    text.replace(text.find("\tfmt"), 1, "\tfresh()\n\t");
    r.show(file, text);
    spill(d / "new.go", "package main\n\nfunc fresh() {}\n");
    r.w->lsp->written({{(d / "new.go").string(), core::Change::What::New}});
    std::optional<core::Lsp::Found> c;
    for (int i = 0; i < 5 && (!c || !c->faults.empty()); ++i) c = r.w->about(r.version, 4s);
    check("gopls: hears of a new file", c && c->faults.empty(), said(c));
}

void test_shell(const fs::path& dir) {
    if (!there("sh")) return;
    const auto d = dir / "sh";
    const std::string file = (d / "main.sh").string();
    const std::string good = "#!/usr/bin/env bash\n. ./lib.sh\nmy_name=é\n# Says hello.\ngreet() {\n    echo \"hello $1\"\n}\ngreet \"$my_name\"\nhelper\n";
    spill(file, good);
    spill(d / "lib.sh", "helper() { true; }\n");
    Real r("sh", d);
    const auto a = r.show(file, good);
    check("bash: nothing wrong", a && std::none_of(a->faults.begin(), a->faults.end(), [](const auto& f) { return f.severity != core::Severity::Note; }), said(a));
    const int at = place(good, "greet \"", 2);
    auto x = r.ask({Wish::Hover, file, at, {}, {}});
    check("bash: what it is", x.words.find("greet") != x.words.npos && x.words.find("Says hello.") != x.words.npos && x.words.find("**") == x.words.npos, x.words);
    x = r.ask({Wish::Definition, file, at, {}, {}});
    check("bash: where it is defined", places(x.files) == "main.sh:5:greet ", places(x.files));
    x = r.ask({Wish::Definition, file, place(good, "\nhelper", 3), {}, {}});
    check("bash: in the file it takes in", places(x.files) == "lib.sh:1:helper ", places(x.files));
    x = r.ask({Wish::Rename, file, at, "greet", "hail"});
    check("bash: another name", x.ok && places(x.files) == "main.sh:5:greet main.sh:8:greet ", places(x.files) + x.words);
    const auto b = r.show(file, good + "cd /nowhere\nif true; then\n");
    check("bash: an error", b && std::any_of(b->faults.begin(), b->faults.end(), [](const auto& f) { return f.severity == core::Severity::Error; }), said(b));
    std::string text = good + "echo \"$\ngre";
    r.show(file, text);
    x = r.ask({Wish::Offers, file, chars(text), {}, {}, chars(text) - 3});
    check("bash: what could be written", offer(x, "greet") != nullptr);
    text = good + "echo $";
    r.show(file, text);
    x = r.ask({Wish::Offers, file, chars(text), {}, {}, chars(text)});
    text = good + "echo \"${my";
    r.show(file, text);
    const auto y = r.ask({Wish::Offers, file, chars(text), {}, {}, chars(text) - 2});
    check("bash: and no program of that name", y.offers.size() == 1 && y.offers[0].put == "my_name", std::to_string(y.offers.size()));
    check("bash: after a $, the variables", offer(x, "my_name") && !offer(x, "greet"), std::to_string(x.offers.size()));
}

void test_python(const fs::path& dir) {
    if (!there("python3")) return;
    const auto d = dir / "py";
    const std::string file = (d / "main.py").string();
    const std::string good = "from box import Box\n\n\ndef make(width):\n    b = Box(width)\n    b.grow(2)\n    return \"é\", b\n\n\nmake(3)\n";
    spill(file, good);
    spill(d / "box.py", "class Box:\n    \"\"\"A é box.\"\"\"\n\n    def __init__(self, width):\n        self.width = width\n\n    def grow(self, by=1):\n        \"\"\"Makes it wider.\"\"\"\n        self.width += by\n");
    Real r("python3", d);
    const auto a = r.show(file, good);
    check("pylsp: nothing wrong", a && std::none_of(a->faults.begin(), a->faults.end(), [](const auto& f) { return f.severity != core::Severity::Note; }), said(a));
    const int at = place(good, "b.grow", 3);
    auto x = r.ask({Wish::Hover, file, at, {}, {}});
    check("pylsp: what it is", x.words.find("grow(by=1)") != x.words.npos && x.words.find("Makes it wider.") != x.words.npos, x.words);
    x = r.ask({Wish::Definition, file, at, {}, {}});
    check("pylsp: where it is defined", places(x.files) == "box.py:7:grow ", places(x.files));
    x = r.ask({Wish::Uses, file, at, {}, {}});
    check("pylsp: where it is used", places(x.files) == "box.py:7:grow main.py:6:grow ", places(x.files));
    x = r.ask({Wish::Name, file, at, {}, {}});
    check("pylsp: it can't say what can be renamed, so the word is", x.ok && x.from == at - 1 && x.to == at + 3, x.words);
    x = r.ask({Wish::Name, file, place(good, "\n\n\ndef", 1), {}, {}});
    check("pylsp: and where there is none, nothing", !x.ok && !x.words.empty(), x.words);
    x = r.ask({Wish::Rename, file, at, "grow", "widen"});
    check("pylsp: another name, in a closed file too", x.ok && places(x.files) == "box.py:7:grow main.py:6:grow ", places(x.files) + x.words);
    const auto b = r.show(file, good + "print(zork)\n");
    check("pylsp: an error", b && b->faults.size() == 1 && b->faults[0].severity == core::Severity::Error && b->faults[0].line == 11, said(b));
    std::string text = good;
    text.replace(text.find("    return"), 0, "    b.gr\n");
    r.show(file, text);
    x = r.ask({Wish::Offers, file, place(text, "b.gr\n", 4), {}, {}, place(text, "b.gr\n", 2)});
    const auto* o = offer(x, "grow");
    check("pylsp: what could be written, and what it takes", o && o->more == "(by)" && core::taken(*o, "    b.", "").put == "grow()", o ? o->more : "not offered");
}

}  // namespace

void test_languages() {
    const auto dir = fs::canonical(fs::temp_directory_path()) / ("naomi-languages-" + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    test_rows();
    test_needs(dir);
    test_changes(dir);
    test_when();
    test_imports();
    test_answers(dir);
    test_go(dir);
    test_shell(dir);
    test_python(dir);
    fs::remove_all(dir);
}
