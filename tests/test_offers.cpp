#include "Watched.hpp"
#include "core/Preview.hpp"
#include "core/Shortcuts.hpp"
#include "json.hpp"
#include "selftest.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// What could be written next: when it is a moment to say so, what still fits, what
// taking one writes, and what is believed of a server's answer. Then the real clangd.

namespace fs = std::filesystem;
using nlohmann::json;
using Wish = core::Lsp::Wish;
using U = core::Units;
using core::Offer;
using core::OfferKind;

namespace {

const std::vector<std::string> kLeads{".", "->", "::"};

// "3 now", "1", "no"
std::string when(const std::string& before) {
    const auto w = core::wanted_at(before, kLeads);
    return w ? std::to_string(w->length) + (w->now ? " now" : "") : "no";
}

void test_when() {
    const std::vector<std::pair<std::string, std::string>> all = {
        {"", "0"}, {"x", "1"}, {"  pu", "2"}, {"  pus", "3 now"}, {"v.", "0 now"}, {"v.p", "1 now"}, {"p->", "0 now"}, {"p-", "0"}, {"a > ", "0"}, {"a >", "0"},
        {"std::", "0 now"}, {"::", "0 now"}, {"a ? b :", "0"}, {"f().", "0 now"}, {"a[1].", "0 now"}, {"this->x_", "2 now"}, {"1", "no"}, {"1.", "no"}, {"12.f", "no"},
        {"0x1f", "no"}, {"x = 3.1", "no"}, {"case 1...", "no"}, {"(a...", "no"}, {"x1.", "0 now"}, {"a1", "2"}, {"été", "3 now"}, {"é.", "0 now"},
        {"#include <", "0 now"}, {"#include \"", "0 now"}, {"  # include \"core/L", "1 now"}, {"#include <sys/", "0 now"}, {"#include <a-b.h", "5 now"}, {"#include <x>", "0"},
        {"#include \"x\" // abc", "3 now"}, {"#inc", "3 now"}, {"#include", "7 now"}, {"include <", "0"}};
    std::string odd;
    for (const auto& [before, want] : all) if (when(before) != want) odd += "[" + before + "] " + when(before) + ", not " + want + "  ";
    check("offers: when it is a moment for them, and when not", odd.empty(), odd);
    check("offers: a dot is nothing in a language that has no use for it", !core::wanted_at("a.", {})->now);
}

void test_fits() {
    const auto f = [](const char* name, const char* typed) { return core::fits(name, typed); };
    check("fits: as it starts, and but for capitals", f("push_back", "push") == 0 && f("push_back", "") == 0 && f("Shell", "she") == 1 && f("x", "x") == 0);
    check("fits: by the starts of its parts", f("push_back", "pb") == 2 && f("push_back", "puba") == 2 && f("getTabAt", "gTa") == 2 && f("on_help_news", "news") == 2 && f("HTTPServer", "hs") == 2 && f("utf8", "u8") == 2);
    check("fits: not by any letters", f("is_swappable_with", "swi") == -1 && f("push_back", "ush") == -1 && f("find_next", "nf") == -1 && f("push_back", "pushx") == -1 && f("a", "ab") == -1);
    const auto t = Clock::now();
    f(std::string(3000, 'a').c_str(), "aaaaaaaaaaaaaaab");
    std::string parts;
    for (int i = 0; i < 40; ++i) parts += "a_";
    f(parts.c_str(), "aaaaaaab");
    check("fits: soon said, whatever the name", Clock::now() - t < 1s);

    const auto named = [](std::vector<std::string> names) {
        std::vector<Offer> out;
        for (auto& n : names) { Offer o; o.name = o.put = o.shown = std::move(n); out.push_back(o); }
        return out;
    };
    const auto left = [](const std::vector<Offer>& all, const char* typed) {
        std::string out;
        for (const int i : core::sift(all, typed)) out += all[static_cast<std::size_t>(i)].name + " ";
        return out;
    };
    const auto all = named({"my_string", "String", "string", "stride", "other"});
    check("sift: what starts like that first, else in the server's order", left(all, "str") == "String string stride my_string ", left(all, "str"));
    check("sift: a capital that was typed is meant", left(all, "Str") == "String string stride my_string ", left(all, "Str"));
    check("sift: all of them for nothing", left(all, "") == "my_string String string stride other ");
    check("sift: none if it is written already", left(named({"width"}), "width").empty() && left(named({"width", "widths"}), "width") == "width widths " && left(all, "zz").empty());
}

std::string took(Offer o, const std::string& before, const std::string& after) {
    const auto t = core::taken(o, before, after);
    // The line afterwards, with | where the caret is
    std::string put = t.put, rest = after;
    std::size_t at = 0;
    for (int n = t.caret; n > 0; --n) do ++at; while (at < put.size() && (static_cast<unsigned char>(put[at]) & 0xC0) == 0x80);
    put.insert(at, "|");
    rest.erase(0, static_cast<std::size_t>(t.over));   // ASCII here
    return before + put + rest;
}

void test_taking() {
    Offer f;
    f.kind = OfferKind::Function;
    f.name = f.put = "width";
    f.more = "(int scale) const";
    Offer none = f;
    none.more = "() const";
    Offer var = f;
    var.kind = OfferKind::Variable;
    var.more = "";
    const auto is = [](const char* what, const std::string& got, const std::string& want) { check(std::string("taken: ") + what, got == want, got); };
    is("a function, and into its brackets", took(f, "  b.", ";"), "  b.width(|);");
    is("one that takes nothing, and past them", took(none, "  b.", ";"), "  b.width()|;");
    Offer both = none;
    both.others = 1;
    is("one that may take something", took(both, "b.", ""), "b.width(|)");
    is("no second pair of brackets", took(f, "b.", "(3)"), "b.width|(3)");
    is("a variable has none", took(var, "", ""), "width|");
    is("one that is only named: its address", took(f, "x(&Box::", ")"), "x(&Box::width|)");
    is("but an && is no address", took(none, "a &&", ""), "a &&width()|");
    is("nor is an & with a space", took(none, "a & ", ""), "a & width()|");
    is("one that is only named: using", took(f, "using ns::", ";"), "using ns::width|;");
    Offer tmpl = f;
    tmpl.more = "<class T>(T x)";
    is("a template's type comes first", took(tmpl, "", ""), "width|");
    is("in the middle of itself", took(f, "b.", "dth;"), "b.width(|);");
    is("in the middle of itself, already called", took(f, "b.", "dth(3)"), "b.width|(3)");
    is("before another word", took(f, "b.", "old"), "b.width|old");
    Offer file;
    file.kind = OfferKind::File;
    file.put = "Lsp.hpp\"";
    is("a header, with its quote", took(file, "#include \"core/", ""), "#include \"core/Lsp.hpp\"|");
    is("a header, whose quote is there", took(file, "#include \"core/", "\""), "#include \"core/Lsp.hpp\"|");
    Offer odd = f;
    odd.put = "größe";
    is("counted in letters, not bytes", took(odd, "", ""), "größe(|)");
    check("taken: whose bracket it is", core::taken(f, "", "").closes && !core::taken(none, "", "").closes && !core::taken(var, "", "").closes);
}

json range(int l1, int c1, int l2, int c2) { return {{"start", {{"line", l1}, {"character", c1}}}, {"end", {{"line", l2}, {"character", c2}}}}; }

void test_reading() {
    const std::string file = "/x/a.cpp";
    std::string text = "#include <vector>\né😀; b.wi\n";   // characters: line 2 starts at 18; "wi" at 24
    const auto ask = [&](const json& items, U u = U::Utf8) {
        core::Lsp::Question q{Wish::Offers, file, 26, {}, {}, 24};
        return core::answer_in(json{{"id", 1}, {"result", items}}.dump(), q, u, "", [&](const std::string&) { return &text; }).offers;
    };
    const auto item = [](const json& more, int from = 10, int to = 12) {
        json j = {{"label", " width(int scale = 1) const"}, {"kind", 2}, {"detail", "int"}, {"filterText", "width"}, {"insertText", "width"}, {"insertTextFormat", 1}, {"sortText", "5"},
                  {"textEdit", {{"newText", "width"}, {"range", range(1, from, 1, to)}}}};
        if (more.is_object()) j.update(more);
        return j;
    };
    auto a = ask({{"isIncomplete", true}, {"items", {item({{"documentation", {{"kind", "plaintext"}, {"value", "From <box>\n@brief Its width.\nIn metres.\n\nMore of it."}}}})}}});
    check("read: a method", a.size() == 1 && a[0].kind == OfferKind::Function && a[0].name == "width" && a[0].shown == "width" && a[0].more == "(int scale = 1) const" && a[0].type == "int" && a[0].put == "width");
    check("read: the first lines of its comment", a.size() == 1 && a[0].words == "Its width.\nIn metres.", a.empty() ? "" : a[0].words);
    check("read: a bare list, too, and in UTF-16", ask(json::array({item({}, 7, 9)}), U::Utf16).size() == 1);
    a = ask(json::array({item({{"sortText", "b"}, {"insertText", "x"}, {"filterText", "x"}, {"label", "x"}, {"textEdit", nullptr}}), item({{"sortText", "a"}})}));
    check("read: in the server's order", a.size() == 2 && a[0].name == "width" && a[1].put == "x");
    a = ask(json::array({item({}), item({{"label", " width()"}}), item({{"label", " width()"}, {"kind", 5}})}));
    check("read: one row for all of a name's arguments", a.size() == 2 && a[0].others == 1 && a[1].others == 0);
    check("read: what is out of use", ask(json::array({item({{"deprecated", true}})})).at(0).old && ask(json::array({item({{"tags", {1}}})})).at(0).old);

    const auto extra = [&](const std::string& s, json r) { return item({{"label", "•width"}, {"additionalTextEdits", json::array({{{"newText", s}, {"range", std::move(r)}}})}}); };
    const auto refused = [&](const char* what, const json& i) { check(std::string("read: refused, ") + what, ask(json::array({i})).empty()); };
    refused("what isn't a member, after a dot", item({{"textEdit", {{"newText", "std::wifstream"}, {"range", range(1, 10, 1, 12)}}}}));
    refused("a member that needs an #include", extra("#include <string>\n", range(1, 0, 1, 0)));
    text[text.find("b.") + 1] = ' ';   // from here on it is a name of its own
    a = ask(json::array({extra("#include <string>\n", range(1, 0, 1, 0))}));
    check("read: an #include it needs", a.size() == 1 && a[0].adds == "#include <string>\n" && a[0].adds_at == 18 && a[0].shown == "width");
    refused("anything else it would add", extra("int x;\n", range(1, 0, 1, 0)));
    refused("two lines at once", extra("#include <a>\nint x;\n", range(1, 0, 1, 0)));
    refused("in the middle of a line", extra("#include <a>\n", range(1, 3, 1, 3)));
    refused("in place of something", extra("#include <a>\n", range(0, 0, 1, 0)));
    refused("below the word", extra("#include <a>\n", range(2, 0, 2, 0)));
    refused("one about another place", item({}, 8, 12));
    refused("one that leaves some of the word", item({}, 10, 11));
    refused("several lines", item({{"textEdit", {{"newText", "a\nb"}, {"range", range(1, 10, 1, 12)}}}}));
    refused("a form to fill in", item({{"insertTextFormat", 2}}));
    refused("any word there is, before it has read the headers", item({{"kind", 1}, {"deprecated", true}}));
    refused("one without a name", item({{"label", ""}}));
    for (const std::string bad : {"", "[]", "{}", "{\"result\":5}", "{\"result\":[1,null,\"x\",[],{\"label\":7}]}", "{\"result\":{\"items\":{}}}", "{\"result\":{\"items\":[{\"label\":\"x\",\"textEdit\":{\"range\":4}}]}}", "{\"error\":7}"})
        if (!core::answer_in(bad, {Wish::Offers, file, 26, {}, {}, 24}, U::Utf8, "", [&](const std::string&) { return &text; }).offers.empty()) check("read: nonsense is nothing: " + bad, false);
    check("read: nonsense is nothing", true);
}

void test_waiting() {
    // Typing against a slow server: putting a letter down takes no time, and the answer
    // to the first question isn't lost to the letters after it.
    Watched w("slow");
    const std::string file = "/tmp/a.cpp";
    std::string text(200000, ' ');
    text += "\nabc";
    w.lsp->show(file, "cpp", 1, text);
    const int first = w.lsp->ask({Wish::Offers, file, 200004, {}, {}, 200001});
    const auto t = Clock::now();
    for (int i = 2; i < 40; ++i) w.lsp->show(file, "cpp", i, text += 'd');
    const auto took = Clock::now() - t;
    const auto a = w.answer(first);
    check("waiting: a slow server doesn't hold up the typing", took < 200ms, std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()) + " ms");
    check("waiting: and its answer comes, about where it was asked", a && a->ok && a->from == 200001 && a->to == 200004 && a->offers.size() == 1 && a->offers[0].put == "at1_3",
          a && !a->offers.empty() ? a->offers[0].put : "nothing");
    Watched dead("mute", 300ms);
    dead.lsp->show(file, "cpp", 1, "abc");
    dead.lsp->ask({Wish::Offers, file, 3, {}, {}, 0});
    check("waiting: one that never answers is given up", dead.end(5s).has_value());
}

void test_real(const fs::path& dir) {
    if (core::find_program("clangd").empty()) { skip("offers: the real clangd", "it isn't installed"); return; }
    std::ofstream(dir / "box.hpp") << "#pragma once\n";
    std::ofstream(dir / "compile_flags.txt") << "-std=c++17\n";
    const std::string file = (dir / "a.cpp").string();
    const std::string head = "#include <vector>\nstruct Box {\n    /// Its width, é.\n    int width(int scale = 1) const;\n    void clear();\n    int wide_one = 0;\n};\n";
    const auto& s = *core::server_for("cpp");
    core::Command c;
    c.args = {core::find_program(s.program)};
    c.args.insert(c.args.end(), s.args.begin(), s.args.end());
    Watched w(c, 20s);
    int version = 0;
    w.lsp->show(file, "cpp", ++version, head);
    check("clangd: has read the file", w.about(version, 60s).has_value());
    // The line as typed so far; what is offered, and what the file is once it is taken.
    std::vector<Offer> all;
    const auto offered = [&](const std::string& before, const std::string& typed) {
        const std::string text = before + typed + "\n}\n";
        const auto chars = [](const std::string& t) { return static_cast<int>(std::count_if(t.begin(), t.end(), [](char x) { return (static_cast<unsigned char>(x) & 0xC0) != 0x80; })); };
        w.lsp->show(file, "cpp", ++version, text);
        const auto a = w.answer(w.lsp->ask({Wish::Offers, file, chars(before + typed), {}, {}, chars(before)}), 60s);
        all = a ? a->offers : std::vector<Offer>{};
        std::string out;
        for (const int i : core::sift(all, typed)) out += all[static_cast<std::size_t>(i)].name + " ";
        return out;
    };
    const auto one = [&](const std::string& name) { const auto i = std::find_if(all.begin(), all.end(), [&](const Offer& o) { return o.name == name; }); return i == all.end() ? Offer{} : *i; };
    auto got = offered(head + "void g() { Box b; /* é😀 */ b.", "");
    check("clangd: the members, after a dot", got.find("width ") != got.npos && got.find("clear ") != got.npos && got.find("wide_one ") != got.npos, got);
    check("clangd: with what each takes, gives and is", one("width").more == "(int scale = 1) const" && one("width").type == "int" && one("width").words == "Its width, é." && one("wide_one").kind == OfferKind::Member,
          one("width").more + "|" + one("width").words);
    got = offered(head + "void g() { Box b; b.", "wi");
    check("clangd: those that fit", got.find("width ") != got.npos && got.find("clear") == got.npos, got);
    got = offered("#include \"", "bo");
    check("clangd: a header beside it", got == "box.hpp\" " && one("box.hpp\"").kind == OfferKind::File && one("box.hpp\"").shown == "box.hpp", got);
    // The standard library is known from what the file includes, a moment after that was read.
    for (const auto until = Clock::now() + 20s; Clock::now() < until;) {
        got = offered(head + "void g() { std::", "vect");
        if (got.find("vector ") != got.npos) break;
        std::this_thread::sleep_for(100ms);
    }
    check("clangd: a name from a header", got.find("vector ") != got.npos && one("vector").adds.empty(), got);
}

}  // namespace

void test_offers() {
    const auto dir = fs::canonical(fs::temp_directory_path()) / ("naomi-offers-" + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    test_when();
    test_fits();
    test_taking();
    test_reading();
    test_waiting();
    test_real(dir);
    fs::remove_all(dir);
}
