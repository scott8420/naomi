#include "core/Markdown.hpp"
#include "core/Palette.hpp"
#include "core/Preview.hpp"
#include "selftest.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

// The preview's rules: Markdown to HTML and back to its lines, links, and what
// a page asks for.

namespace core = naomi::core;

namespace {

std::string squeezed(std::string s) {   // without the marks and the line ends between tags
    const std::string mark = std::string(" ") + core::kLineMark;
    for (auto i = s.find(mark); i != std::string::npos; i = s.find(mark)) s.erase(i, mark.size());
    std::erase(s, '\n');
    return s;
}

std::string shown(const std::vector<int>& v) {
    std::string out;
    for (const int n : v) out += std::to_string(n) + " ";
    return out;
}

void test_markdown() {
    const auto is = [](const std::string& name, const std::string& in, const std::string& want) {
        const auto got = squeezed(core::markdown_page(in).html);
        check("markdown: " + name, got == want, got == want ? "" : got);
    };
    is("a paragraph", "one *two* **three** `f<o>`", "<p>one <em>two</em> <strong>three</strong> <code>f&lt;o&gt;</code></p>");
    is("a table", "|a|b|c|\n|---|:-:|--:|\n|1|2|3|\n",
       "<table><thead><tr><th>a</th><th class=\"center\">b</th><th class=\"right\">c</th></tr></thead>"
       "<tbody><tr><td>1</td><td class=\"center\">2</td><td class=\"right\">3</td></tr></tbody></table>");
    is("a task list", "- [ ] a\n- [x] b\n",
       "<ul><li class=\"task\"><input type=\"checkbox\" disabled>a</li><li class=\"task\"><input type=\"checkbox\" disabled checked>b</li></ul>");
    is("a code block", "```c++\nif (a < b) {}\n```\n", "<pre><code class=\"language-c++\">if (a &lt; b) {}</code></pre>");
    is("struck out, and a bare address", "~~no~~ https://a.b/c",
       "<p><del>no</del> <a href=\"https://a.b/c\">https://a.b/c</a></p>");
    is("a numbered list that starts later", "3. a\n4. b\n", "<ol start=\"3\"><li>a</li><li>b</li></ol>");
    is("a picture, its words plain", "![a *b* \"c\"](my pic.png)\n\n![a *b*](<my pic.png> \"T\")",
       "<p>![a <em>b</em> &quot;c&quot;](my pic.png)</p><p><img src=\"my%20pic.png\" alt=\"a b\" title=\"T\"></p>");
    is("a link can't break out of its quotes", "[x](<a\"onclick=b> \"t\\\"u\")", "<p><a href=\"a%22onclick=b\" title=\"t&quot;u\">x</a></p>");
    is("entities stay", "&copy; & &lt;b&gt;", "<p>&copy; &amp; &lt;b&gt;</p>");
    is("HTML goes through", "<b>x</b>\n\n<div>\ny\n</div>\n", "<p><b>x</b></p><div>y</div>");
    is("nothing", "", "");
    is("headings have GitHub's ids, and two alike differ", "# Next session!\n\n## `a_b` & C-d\n\n# Next session!\n",
       "<h1 id=\"next-session\">Next session!</h1><h2 id=\"a_b--c-d\"><code>a_b</code> &amp; C-d</h2><h1 id=\"next-session-1\">Next session!</h1>");
    is("front matter is not a heading", "---\nname: x\n---\n# A\n",
       "<pre class=\"front\"><code>---name: x---</code></pre><h1 id=\"a\">A</h1>");
    is("a rule at the top is a rule", "---\n\nx\n", "<hr><p>x</p>");

    const auto lines = [](const std::string& name, const std::string& in, const std::vector<int>& want) {
        const auto page = core::markdown_page(in);
        check("lines: " + name, page.lines == want, shown(page.lines));
        std::size_t marks = 0;
        for (auto i = page.html.find(core::kLineMark); i != std::string::npos; i = page.html.find(core::kLineMark, i + 1)) ++marks;
        check("lines: " + name + ": one for each mark", marks == page.lines.size());
    };
    lines("headings and paragraphs", "# a\n\nb\nc\n\n\nd\n", {1, 3, 7});
    lines("lists, an item inside another", "- a\n- b\n\n  c\n  - d\n", {1, 1, 2, 2, 4, 5});
    lines("a fence is at its own line, not its first words'", "x\n\n```\na\nb\n```\n\ny\n", {1, 3, 8});
    lines("a table's rows", "|a|\n|---|\n|b|\n|c|\n", {1, 3, 4});
    lines("an empty item doesn't take the next one's line", "-\n- a\n", {0, 2});
    lines("a task", "a\n\n- [ ]\n- [x] b\n", {1, 3, 4});
    lines("after front matter", "---\na: b\n---\n\n# c\n", {1, 5});
    lines("Windows line ends", "# a\r\n\r\nb\r\n", {1, 3});
    lines("a quote", "a\n\n> b\n>\n> c\n", {1, 3, 5});
    const auto before = core::markdown_page("a\n\nb\n"), after = core::markdown_page("a\n\n\n\nb\n");
    check("lines: moving a paragraph down leaves its HTML as it was", before.html == after.html && before.lines != after.lines);
    check("lines: the total", core::markdown_page("a\nb\n").total == 3 && core::markdown_page("").total == 1);

    std::ifstream f(std::string(NAOMI_SOURCE_DIR) + "/README.md");
    const std::string readme((std::istreambuf_iterator<char>(f)), {});
    auto page = core::markdown_page(readme);
    std::erase(page.lines, 0);   // a table's empty heading row has no words to go by
    check("lines: our README's run in order", !page.lines.empty() && std::is_sorted(page.lines.begin(), page.lines.end()) &&
          page.lines.front() == 1 && page.lines.back() <= page.total);
}

void test_kinds() {
    using K = core::PreviewKind;
    check("preview: by name", core::preview_kind("/a/HANDOFF.md") == K::Markdown && core::preview_kind("/a/X.HTML") == K::Html &&
          core::preview_kind("/a/i.svg") == K::Svg && core::preview_kind("/a/main.cpp") == K::None && core::preview_kind("") == K::None &&
          core::preview_kind("/a.md/x") == K::None);

    const auto wants = [](const std::string& name, K kind, const std::string& text, bool want) {
        check("wants more: " + name, core::wants_more(kind, text) == want);
    };
    wants("a script", K::Html, "<p>a<SCRIPT>1</SCRIPT>", true);
    wants("a handler", K::Html, "<p class='a' onClick = \"x()\">", true);
    wants("a web picture", K::Html, "<img alt=\"\" src='https://a.b/c.png'>", true);
    wants("an address without https:", K::Html, "<img src=//a.b/c.png>", true);
    wants("a web stylesheet", K::Html, "<link rel=stylesheet href=\"http://a.b/c.css\">", true);
    wants("a web font", K::Html, "<style>@font-face { src: url( 'https://a.b/c') }</style>", true);
    wants("not a link", K::Html, "<a href=\"https://a.b\">on = off</a> x < y", false);
    wants("not a file beside it", K::Html, "<img src=\"a.png\"><link href=\"a.css\">", false);
    wants("not the word", K::Html, "<p title=\"on\">onclick=</p>", false);
    wants("an SVG's web picture", K::Svg, "<svg><image xlink:href=\"https://a.b/c.png\"/></svg>", true);
    wants("not an SVG's own names", K::Svg, "<svg xmlns=\"http://www.w3.org/2000/svg\"><use href=\"#a\"/></svg>", false);
    wants("Markdown's web picture", K::Markdown, "a ![b](https://a.b/c.svg)", true);
    wants("not Markdown's own picture, nor its links", K::Markdown, "![b](c.png) [d](https://a.b) ![e](f.png)", false);
    wants("not a script in Markdown: it never runs", K::Markdown, "<script>1</script>", false);
}

void test_links() {
    using K = core::Link::Kind;
    const std::string here = "/p/docs/HANDOFF.md";
    const auto is = [&](const std::string& uri, K kind, const std::string& path, const std::string& anchor, int line = 0) {
        const auto l = core::resolve_link(uri, here);
        check("link: " + uri, l.kind == kind && l.path == path && l.anchor == anchor && l.line == line, l.path + " | " + l.anchor);
    };
    is("https://a.b/c#d", K::Web, "", "");
    is("MAILTO:a@b.c", K::Web, "", "");
    is("javascript:alert(1)", K::Nothing, "", "");
    is("data:text/html,x", K::Nothing, "", "");
    is("smb://server/x", K::Nothing, "", "");
    is("file://server/x.md", K::Nothing, "", "");
    is("file:///p/docs/HANDOFF.md#s005--what", K::Here, here, "s005--what");
    is("file:///p/docs/../a%20b%23.md?x#caf%C3%A9", K::File, "/p/a b#.md", "café");
    is("file://localhost/p/src/a.cpp#L20", K::File, "/p/src/a.cpp", "L20", 20);
    is("file:///p/a%00b", K::Nothing, "", "");
    const std::string odd = "/p/a b/100%/é#?.md";
    check("link: a path to an address and back", core::resolve_link(core::file_uri(odd), "").path == odd, core::file_uri(odd));
}

// preview.css wears the palette's names and no colour of its own.
void test_page_look() {
    std::ifstream f(std::string(NAOMI_SOURCE_DIR) + "/resources/preview/page.css");
    const std::string css((std::istreambuf_iterator<char>(f)), {});
    check("page: page.css is there, its braces balance", !css.empty() && std::count(css.begin(), css.end(), '{') == std::count(css.begin(), css.end(), '}'));
    check("page: no colour written out", css.find('#') == std::string::npos && css.find("rgb(") == std::string::npos);
    core::Palette p;
    for (const auto& n : core::palette_names()) p.colours[n] = "#123456";
    const std::string names = core::palette_page(p);
    std::string strange;
    for (auto i = css.find("var(--"); i != std::string::npos; i = css.find("var(--", i + 1)) {
        const auto name = css.substr(i + 4, css.find_first_of(",)", i) - i - 4);
        if (names.find(" " + name + ": #123456;") == std::string::npos) strange += name + " ";
    }
    check("page: only names a palette sets", strange.empty(), strange);
}

}  // namespace

void test_preview() {
    test_markdown();
    test_kinds();
    test_links();
    test_page_look();
}
