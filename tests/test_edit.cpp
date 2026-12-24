#include "core/EditorConfig.hpp"
#include "core/Formatters.hpp"
#include "core/Languages.hpp"
#include "core/LineEdits.hpp"
#include "selftest.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <unistd.h>

// The keys that work on lines, .editorconfig, and the languages chosen by hand.
// In the texts below < and > are the selection's ends and | is a bare caret.

namespace core = naomi::core;
namespace fs = std::filesystem;

namespace {

std::string applied(const std::string& text, const std::vector<core::Edit>& edits) {
    std::string out;
    return core::apply_edits(text, edits, out) ? out : "(they don't fit)";
}

struct Marked { std::string text; core::Caret caret; };

Marked read(std::string s) {
    Marked m;
    if (const auto bar = s.find('|'); bar != std::string::npos) {
        s.erase(bar, 1);
        return {s, {bar, bar}};
    }
    const auto a = s.find('<');
    s.erase(a, 1);
    const auto b = s.find('>');
    s.erase(b, 1);
    return {s, {b, a}};
}

std::string write(const std::string& text, const core::Caret& c) {
    std::string s = text;
    if (c.at == c.other) return s.insert(std::min(c.at, s.size()), "|");
    s.insert(std::max(c.at, c.other), ">");
    return s.insert(std::min(c.at, c.other), "<");
}

const core::CommentMarks kC{"//", "/*", "*/"}, kSh{"#", "", ""}, kHtml{"", "[!", "!]"}, kBat{"rem", "", ""};

void comment(const std::string& name, const std::string& from, const core::CommentMarks& marks, const std::string& to) {
    const auto m = read(from);
    const auto r = core::toggle_comment(m.text, m.caret, marks);
    const std::string got = write(applied(m.text, r.edits), r.caret);
    check("comment: " + name, got == to, got == to ? "" : got);
}

void twice(const std::string& from, const core::CommentMarks& marks) {
    const auto m = read(from);
    const auto once = core::toggle_comment(m.text, m.caret, marks);
    const std::string there = applied(m.text, once.edits);
    const auto back = core::toggle_comment(there, once.caret, marks);
    check("comment: twice is nothing: " + from.substr(0, from.find('\n')), there != m.text && applied(there, back.edits) == m.text);
}

void duplicate(const std::string& name, const std::string& from, bool down, const std::string& to) {
    const auto m = read(from);
    const auto r = core::duplicate_lines(m.text, m.caret, down);
    const std::string got = write(applied(m.text, r.edits), r.caret);
    check("duplicate: " + name, got == to, got == to ? "" : got);
}

void lines() {
    comment("the caret's line", "a\n  b|c\nd\n", kC, "a\n  // b|c\nd\n");
    comment("and off again", "a\n  // b|c\nd\n", kC, "a\n  b|c\nd\n");
    comment("off without the space", "  //b|c\n", kC, "  b|c\n");
    comment("in line, at the shallowest", "<  if\n    x\n\n  end\n>z\n", kSh, "<  # if\n  #   x\n\n  # end\n>z\n");
    comment("some already: one more round", "<# a\nb>\n", kSh, "<# # a\n# b>\n");
    comment("a line the selection only reaches stays out", "<a\n>b\n", kSh, "<# a\n>b\n");
    comment("tabs and spaces share nothing", "<\ta\n  b>", kSh, "<# \ta\n#   b>");
    comment("blank lines don't count", "<# a\n\n   \n# b>", kSh, "<a\n\n   \nb>");
    comment("an empty line: one to write in", "a\n|\nb", kC, "a\n// |\nb");
    comment("an empty file", "|", kSh, "# |");
    comment("letters are a word", "remove| x\n", kBat, "rem remove| x\n");
    comment("in capitals too", "REM x|\n", kBat, "x|\n");
    comment("CRLF kept", "<a\r\nb>\r\n", kSh, "<# a\r\n# b>\r\n");
    comment("accents", "é|é\n", kC, "// é|é\n");
    comment("around, where there is no other kind", "<  a\n  b>\nc", kHtml, "<  [! a\n  b !]>\nc");
    comment("around, off", "<  [! a\n  b !]>\nc", kHtml, "<  a\n  b>\nc");
    comment("around nothing: one to write in", "|\n", kHtml, "[! | !]\n");
    comment("not inside another", "<a [! b !] c>", kHtml, "<a [! b !] c>");
    comment("two on a line are not one", "<[! a !] [! b !]>", kHtml, "<[! a !] [! b !]>");
    check("comment: and it says why", !core::toggle_comment("a [! b !]", {0, 0}, kHtml).why.empty() && !core::toggle_comment("a", {0, 0}, {}).why.empty());
    for (const char* t : {"<int a;\n\tint b;\n\n        c>\nd", "x|", "    x|\n"}) { twice(t, kC); twice(t, kHtml); }

    duplicate("down, the caret goes along", "a\nb|c\nd\n", true, "a\nbc\nb|c\nd\n");
    duplicate("up, it stays", "a\nb|c\nd\n", false, "a\nb|c\nbc\nd\n");
    duplicate("the last line has no ending", "a\nb|", true, "a\nb\nb|");
    duplicate("the only line", "ab|", false, "ab|\nab");
    duplicate("several", "<a\nb>\nc", true, "a\nb\n<a\nb>\nc");
    duplicate("whole lines", "<a\nb\n>c", true, "a\nb\n<a\nb\n>c");
    duplicate("an empty line", "a\n|\nb", true, "a\n\n|\nb");
    duplicate("CRLF, the last line", "a\r\nb|", true, "a\r\nb\r\nb|");
    duplicate("the empty line at the very end", "a\n|", true, "a\n\n|");

    using P = std::optional<std::pair<int, int>>;
    check("place: 120", core::parse_place("120") == P{{120, 1}} && core::parse_place(" 120 ") == P{{120, 1}});
    check("place: 120:7", core::parse_place("120:7") == P{{120, 7}} && core::parse_place("120, 7") == P{{120, 7}} && core::parse_place("120:") == P{{120, 1}});
    check("place: 0 is the first", core::parse_place("0:0") == P{{1, 1}});
    check("place: past any file", core::parse_place("99999999999999999999") && core::parse_place("99999999999999999999")->first > 100'000'000);
    check("place: not one", !core::parse_place("") && !core::parse_place("abc") && !core::parse_place("12x") && !core::parse_place("-3") && !core::parse_place(":4"));
}

void globs() {
    const auto is = [](const std::string& glob, const std::string& yes, const std::string& no) {
        check("glob: " + glob, (yes.empty() || core::glob_matches(glob, yes)) && (no.empty() || !core::glob_matches(glob, no)), yes + " / " + no);
    };
    is("*", "a/b.c", "");
    is("*.cpp", "src/core/a.cpp", "a.cpp.txt");
    is("Makefile", "sub/Makefile", "Makefile.am");
    is("src/*.cpp", "src/a.cpp", "src/core/a.cpp");
    is("/a.c", "a.c", "b/a.c");
    is("src/**.cpp", "src/core/a.cpp", "a.cpp");
    is("src/**/a.cpp", "src/a.cpp", "src/ba.cpp");
    is("src/**/a.cpp", "src/x/y/a.cpp", "xsrc/a.cpp");
    is("a?c", "aéc", "a/c");
    is("[abx-z].c", "y.c", "d.c");
    is("[!ab].c", "c.c", "a.c");
    is("[a/b].c", "", "a.c");
    is("*.{js,ts}", "x.ts", "x.tsx");
    is("{a,b{c,d}}.x", "bd.x", "b.x");
    is("{a,}.x", ".x", "b.x");
    is("*.{js}", "x.{js}", "x.js");
    is("v{1..12}", "v12", "v13");
    is("v{-3..3}", "v-2", "v4");
    is("\\*.c", "*.c", "a.c");
    is("{package.json,.travis.yml}", "sub/.travis.yml", "ackage.json");
    is("a{b", "a{b", "ab");
    is("", "", "x");
    const auto start = std::chrono::steady_clock::now();
    std::string stars, braces;
    for (int i = 0; i < 40; ++i) { stars += "*a"; braces += "{a,b}"; }
    core::glob_matches(stars + "z", std::string(400, 'a'));
    core::glob_matches(braces, std::string(40, 'c'));
    check("glob: a nasty one is not slow", std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
}

void rules() {
    const fs::path root = fs::temp_directory_path() / ("naomi_selftest_rules_" + std::to_string(::getpid()));
    fs::remove_all(root);
    fs::create_directories(root / "p/web/deep");
    const auto spill = [](const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; };
    spill(root / ".editorconfig", "[*]\nindent_size = 7\n");
    spill(root / "p/.editorconfig",
          "\xEF\xBB\xBF; ours\r\nroot = True\r\n\r\n[*]\r\nIndent_Style = Space\r\nindent_size = 4\r\ntrim_trailing_whitespace = true\r\ninsert_final_newline=true\r\n"
          "[*.md]\r\ntrim_trailing_whitespace = false\r\n[Makefile]\r\nindent_style = tab\r\n[*.go]\r\nindent_style=tab\r\nindent_size=tab\r\ntab_width=8 ; wide\r\n"
          "[*.bat]\r\nend_of_line = crlf\r\ncharset = latin1\r\n[*.odd]\r\nindent_size = huge\r\nindent_style = diagonal\r\n");
    spill(root / "p/web/.editorconfig", "[*.{js,css}]\nindent_size = 2\n[deep/*.js]\nindent_size = unset\n");
    const auto of = [&](const char* p) { return core::editor_rules((root / p).string()); };
    using I = core::Indent;

    const auto cpp = of("p/a.cpp");
    check("rules: the project's, and not beyond its root", cpp.tabs == false && cpp.indent == 4 && cpp.trim && cpp.final_newline);
    check("rules: nearer wins, the rest still holds", of("p/web/a.js").indent == 2 && of("p/web/a.js").trim && of("p/web/a.html").indent == 4);
    check("rules: unset is none", !of("p/web/deep/a.js").indent);
    check("rules: off for one kind", !of("p/a.md").trim && of("p/a.md").final_newline);
    check("rules: a tab is as wide as it says", core::indent_for(of("p/a.go"), false, false) == I{true, 8, 8});
    check("rules: nonsense is left out", !of("p/a.odd").indent && !of("p/a.odd").tabs);
    check("rules: a new file's bytes", core::new_file_format(of("p/a.bat")).eol == core::Eol::CrLf &&
          core::new_file_format(of("p/a.bat")).encoding == core::Encoding::Windows1252 && core::new_file_format(cpp).eol == core::Eol::Lf);
    check("rules: no file, no rules", core::editor_rules("") == core::EditorRules{});
    check("rules: from outside a project too", of("x.c").indent == 7);

    check("indent: 4 spaces when nobody says", core::indent_for({}, false, false) == I{false, 4, 4});
    check("indent: tabs if it has them", core::indent_for({}, false, true) == I{true, 4, 4});
    check("indent: the project wins over the text", core::indent_for(cpp, false, true) == I{false, 4, 4});
    check("indent: but never in a Makefile", core::indent_for(cpp, true, false).tabs && core::indent_for(of("p/web/a.js"), true, false) == I{true, 2, 2});
    check("indent: said short", core::indent_name({false, 2, 2}) == "2 spaces" && core::indent_name({true, 8, 8}) == "Tabs");

    // What a save writes: only what was asked, and never where spaces mean something.
    const std::string messy = "a  \n\tb\t\r\n\nc ";
    check("on save: trimmed, and a last newline", core::as_rules_say(messy, cpp, false, false) == "a\n\tb\r\n\nc\n");
    check("on save: nothing asked, nothing done", core::as_rules_say(messy, {}, false, false) == messy);
    core::EditorRules one;
    one.final_newline = true;
    check("on save: only the newline", core::as_rules_say(messy, one, false, false) == messy + "\n" && core::as_rules_say("", one, false, false).empty() &&
          core::as_rules_say("a\n\n", one, false, false) == "a\n\n");
    one = {};
    one.trim = true;
    check("on save: only the spaces", core::as_rules_say(messy, one, false, false) == "a\n\tb\r\n\nc");
    check("on save: Markdown keeps its line breaks", core::as_rules_say("a  \nb \n", one, true, false) == "a  \nb\n");
    check("on save: a patch is left alone", core::as_rules_say(messy, cpp, false, true) == messy);

    // The formatters indent as typing does.
    const auto command = [&](const char* id, const std::string& path, const std::string& text) {
        const core::Formatter* f = nullptr;
        for (const auto& one_of : core::formatters()) if (one_of.id == id) f = &one_of;
        core::FormatJob job;
        job.with = f;
        job.path = path;
        job.text = text;
        std::string all;
        for (const auto& a : core::format_command(job, "t").args) all += a + " ";
        return all;
    };
    check("format: the project's indent, not the text's", command("json", (root / "p/web/a.css").string(), "{\n    \"a\": 1\n}\n") == "t --indent 2 . ",
          command("json", (root / "p/web/a.css").string(), "{\n    \"a\": 1\n}\n"));
    check("format: its tabs", command("json", (root / "p/a.go").string(), "{\n    \"a\": 1\n}\n") == "t --tab . ");
    check("format: its tabs, as wide as they are", command("cpp", (root / "p/a.go").string(), "x").find("IndentWidth: 8, TabWidth: 8") != std::string::npos);
    fs::remove_all(root);
}

void languages() {
    const fs::path root = fs::temp_directory_path() / ("naomi_selftest_languages_" + std::to_string(::getpid()));
    fs::remove_all(root);
    const std::string file = (root / "deep/languages.json").string();
    std::string why;
    const auto id = [](const char* f) { return core::Languages::id_of(f); };
    core::Languages l;
    l.put(id("/p/notes"), "markdown");
    l.put(id("/p/sub/x"), core::Languages::kPlain);
    l.put(id("#1"), "python");
    check("languages: kept, but not a tab's with no file", l.save(file, why), why);
    core::Languages back;
    back.load(file);
    check("languages: read back", back.of("/p/notes") == "markdown" && back.of("/p/sub/x") == core::Languages::kPlain && !back.of("#1"));
    l.moved("/p", "/q");
    check("languages: a renamed folder takes them along", l.of("/q/notes") == "markdown" && l.of("/q/sub/x") && !l.of("/p/notes"));
    l.moved("/q", "/p");
    l.moved("/p/other", "/p/notes");
    check("languages: a new file is not what the old one was", !l.of("/p/notes"));

    l.saved_as("#1", "/p/script", true);
    check("languages: saved under a name that doesn't say", l.of("/p/script") == "python");
    l.put(id("#1"), std::nullopt);
    check("languages: undoing it then still works", !l.of("/p/script"));
    l.put(id("#2"), "python");
    l.saved_as("#2", "/p/a.cpp", false);
    check("languages: a name that says wins", !l.of("/p/a.cpp"));
    l.put(id("/p/a"), "cpp");
    l.saved_as("/p/a", "/p/b", true);
    check("languages: Save As: both", l.of("/p/a") == "cpp" && l.of("/p/b") == "cpp");

    for (const char* bad : {"{", "{}", "[1, {\"path\": 3}, {\"path\": \"x\", \"language\": \"c\"}]"}) {
        std::ofstream(file) << bad;
        back.load(file);
        check(std::string("languages: nonsense is none: ") + bad, !back.of("x") && !back.of("/p/notes"));
    }
    for (int i = 0; i < 600; ++i) l.put(id(("/many/" + std::to_string(i)).c_str()), "c");
    l.save(file, why);
    back.load(file);
    check("languages: only the latest 500", !back.of("/many/99") && back.of("/many/100") && back.of("/many/599"));

    const std::vector<std::pair<std::string, std::string>> names = {{"By name: C", ""}, {"ASP", "asp"}, {"C", "c"}, {"C#", "c-sharp"}, {"C++", "cpp"},
                                                                    {"CSS", "css"}, {"Objective-C", "objc"}, {"GAP C", "gap"}, {"sh", "sh"}};
    using V = std::vector<std::size_t>;
    check("pick: itself first, then its start, a word, anywhere", core::matching_names(names, "c") == V{2, 3, 4, 5, 0, 7, 6});
    check("pick: by its id too", core::matching_names(names, "cpp") == V{4});
    check("pick: nothing typed is all", core::matching_names(names, " ").size() == names.size());
    fs::remove_all(root);
}

}  // namespace

void test_edit() {
    lines();
    globs();
    rules();
    languages();
}
