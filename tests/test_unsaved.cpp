#include "core/DiskNews.hpp"
#include "core/Unsaved.hpp"
#include "selftest.hpp"

#include <csignal>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

// Text that was never saved must outlive the program, and an open file that
// something else wrote to must never cost you yours.

namespace fs = std::filesystem;
using namespace naomi::core;

namespace {

std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
void put(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }
mode_t mode(const fs::path& p) {
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0 ? st.st_mode & 07777 : 0;
}
std::size_t runs(const fs::path& dir) {
    std::error_code ec;
    return fs::exists(dir, ec) ? static_cast<std::size_t>(std::distance(fs::directory_iterator(dir), fs::directory_iterator{})) : 0;
}
bool same(const Unsaved& a, const Unsaved& b) {
    return a.file == b.file && a.path == b.path && a.text == b.text && a.stamp == b.stamp && a.line == b.line && a.column == b.column &&
           a.format.encoding == b.format.encoding && a.format.bom == b.format.bom && a.format.eol == b.format.eol;
}

void test_one_file(const fs::path& base) {
    std::string why;
    Unsaved back;
    const auto round = [&](const std::string& name, Unsaved u) {
        u.file = (base / "one.unsaved").string();
        why.clear();
        check("kept: " + name, keep_unsaved(u, why) && read_unsaved(u.file, back, why) && same(u, back), why);
    };
    const Stamp stamp = stamp_of("what was there");
    round("everything comes back", {"", "/p/main.cpp", {Encoding::Utf16LE, true, Eol::CrLf}, stamp, 12, 7, "int main() {}\n", 0});
    round("an Untitled", {"", "", {}, {}, 1, 1, "words", 0});
    round("no text at all", {"", "/p/a", {}, stamp, 1, 1, "", 0});
    round("line endings and a BOM inside, as they are", {"", "/p/a", {Encoding::Utf8, false, Eol::Mixed}, stamp, 1, 1, "\xEF\xBB\xBF" "a\r\nb\rc\n\n", 0});
    round("text that looks like our first line", {"", "/p/a", {}, stamp, 1, 1, "{\"naomi\":1,\"path\":\"/etc/passwd\"}\nx", 0});
    round("a path with quotes and a newline", {"", "/p/a \"b\"\nc", {}, stamp, 1, 1, "x", 0});
    round("a path that is not UTF-8", {"", "/p/caf\xE9.txt", {}, stamp, 1, 1, "x", 0});
    std::string big(3'000'000, 'x');
    for (std::size_t i = 80; i < big.size(); i += 81) big[i] = '\n';
    round("three megabytes", {"", "/p/big", {}, stamp, 30000, 1, big, 0});

    const std::string file = (base / "one.unsaved").string();
    check("kept: only you can read it", mode(file) == 0600);
    check("kept: it knows when", back.when > 1'700'000'000);

    put(file, "no first line of ours, but\nsomebody's words\n");
    check("damaged first line: the words still come back", read_unsaved(file, back, why) && back.path.empty() && back.text == slurp(file));
    put(file, "{\"naomi\":1,\"path\":7,\"encoding\":99,\"eol\":-4,\"line\":\"x\",\"column\":-2}\nx");
    check("nonsense in the first line does no harm",
          read_unsaved(file, back, why) && back.path.empty() && back.text == "x" && back.line == 1 && back.column == 1 && back.format.eol == Eol::Lf);
    put(file, "{\"naomi\":1}\n\xFF\xFE");
    check("not text: refused, and left there", !read_unsaved(file, back, why) && fs::exists(file));

    // A copy that can't be written must not cost the last good one.
    Unsaved u{file, "/p/a", {}, stamp, 1, 1, "good", 0};
    keep_unsaved(u, why);
    if (::geteuid() == 0) skip("kept: a failure leaves the last good one", "root writes anywhere");
    else {
        ::chmod(base.c_str(), 0500);
        u.text = "never";
        why.clear();
        check("kept: a failure is reported", !keep_unsaved(u, why) && !why.empty(), why);
        ::chmod(base.c_str(), 0700);
        check("kept: a failure leaves the last good one", read_unsaved(file, back, why) && back.text == "good");
    }
    fs::remove(file);
    check("kept: nothing else left beside it", fs::is_empty(base));

    const std::string mine = (base / "mine.txt").string();
    put(mine, "on the disk\r\n");
    check("offer: not what was saved after all", !worth_offering({"", mine, {}, {}, 1, 1, "on the disk\n", 0}));
    check("offer: what differs", worth_offering({"", mine, {}, {}, 1, 1, "mine\n", 0}));
    check("offer: when the file is gone", worth_offering({"", mine + "x", {}, {}, 1, 1, "mine\n", 0}));
    check("offer: a file you had emptied", worth_offering({"", mine, {}, {}, 1, 1, "", 0}));
    check("offer: not an empty Untitled", !worth_offering({"", "", {}, {}, 1, 1, "", 0}));
    fs::remove(mine);
    check("offer: says which file", describe({"", "/home/s/main.cpp", {}, {}, 1, 1, "x", 0}) == "“main.cpp” in /home/s");
    check("offer: or its first words", describe({"", "", {}, {}, 1, 1, "\n\n  Buy milk\nand", 0}) == "Untitled: “Buy milk”");
    std::string e;
    for (int i = 0; i < 60; ++i) e += "é";
    check("offer: cut between characters", valid_utf8(describe({"", "", {}, {}, 1, 1, "x" + e, 0})));
}

void test_rooms(const fs::path& base) {
    const std::string root = (base / "state" / "unsaved").string();
    std::string why;
    std::vector<std::string> bad;
    {
        UnsavedRooms r(root);
        check("rooms: a first start finds nothing and makes nothing", r.left_behind(bad).empty() && !fs::exists(root));
        const auto a = r.new_file(why), b = r.new_file(why);
        check("rooms: each tab gets its own", !a.empty() && a != b, why);
        check("rooms: only you can look in", mode(root) == 0700 && mode(fs::path(a).parent_path()) == 0700);
        keep_unsaved({a, "/p/a", {}, {}, 1, 1, "a", 0}, why);
        forget_unsaved(a);
    }
    check("rooms: a run that ends with all saved leaves nothing", runs(root) == 0);

    // The real thing: a process that is killed.
    int ready[2];
    if (::pipe(ready) != 0) { check("a pipe", false); return; }
    const pid_t child = ::fork();
    if (child == 0) {
        UnsavedRooms r(root);
        const auto a = r.new_file(why), b = r.new_file(why);
        keep_unsaved({a, "/p/a", {}, {}, 3, 2, "from the dead", 0}, why);
        keep_unsaved({b, "", {}, {}, 1, 1, "untitled too", 0}, why);
        if (::write(ready[1], "x", 1) != 1) ::_exit(1);
        for (;;) ::pause();
    }
    char c = 0;
    const bool started = ::read(ready[0], &c, 1) == 1;
    ::close(ready[0]);
    ::close(ready[1]);
    {
        UnsavedRooms r(root);
        check("rooms: a Naomi that is still running keeps its own", started && r.left_behind(bad).empty() && runs(root) == 1);
    }
    ::kill(child, SIGKILL);
    ::waitpid(child, nullptr, 0);
    {
        UnsavedRooms r(root);
        const auto left = r.left_behind(bad);
        check("rooms: killed, and all of it is there", left.size() == 2 && bad.empty() && left[0].text == "from the dead" && left[0].line == 3 && left[1].text == "untitled too");
        UnsavedRooms other(root);
        check("rooms: offered to one Naomi at a time", other.left_behind(bad).empty());
    }
    {
        UnsavedRooms r(root);
        const auto left = r.left_behind(bad);
        check("rooms: “not now” leaves it for next time", left.size() == 2);
        forget_unsaved(left[0].file);
    }
    {
        UnsavedRooms r(root);
        const auto left = r.left_behind(bad);
        check("rooms: only what was forgotten is gone", left.size() == 1 && left[0].text == "untitled too");
        put(fs::path(left[0].file).parent_path() / "x.unsaved", "\xFF\xFF");
        forget_unsaved(left[0].file);
    }
    {
        UnsavedRooms r(root);
        check("rooms: what can't be read is named", r.left_behind(bad).empty() && bad.size() == 1);
    }
    check("rooms: and never deleted", bad.size() == 1 && fs::exists(bad.front()));
    if (!bad.empty()) fs::remove(bad.front());
    {
        UnsavedRooms r(root);
        bad.clear();
        r.left_behind(bad);
    }
    check("rooms: a run with nothing left in it goes", runs(root) == 0);
}

void test_keeper(const fs::path& base) {
    std::mutex lock;
    std::vector<std::string> news;
    std::string why;
    Unsaved back;
    const std::string a = (base / "a.unsaved").string(), nowhere = (base / "no" / "x.unsaved").string();
    Keeper k([&](const std::string& what) { const std::lock_guard hold(lock); news.push_back(what); });
    for (int i = 0; i <= 200; ++i) k.keep({a, "/p/a", {}, {}, 1, 1, "version " + std::to_string(i), 0});
    k.finish();
    check("keeper: the last version is the one on the disk", read_unsaved(a, back, why) && back.text == "version 200", back.text);
    bool left = false;
    for (int i = 0; i < 50; ++i) {
        k.keep({a, "/p/a", {}, {}, 1, 1, "x", 0});
        if (i % 3 == 0) ::usleep(300);   // sometimes while it is being written
        k.forget(a);
        k.finish();
        left = left || fs::exists(a);
    }
    check("keeper: forgotten is forgotten, whatever it was doing", !left);
    check("keeper: no news is good news", news.empty());
    for (int i = 0; i < 3; ++i) { k.keep({nowhere, "", {}, {}, 1, 1, "x", 0}); k.finish(); }
    check("keeper: trouble is said once", news.size() == 1 && !news.front().empty(), news.empty() ? "" : news.front());
    k.keep({a, "", {}, {}, 1, 1, "x", 0});
    k.finish();
    check("keeper: and that it is over", news.size() == 2 && news.back().empty());
    k.forget(a);
}

void test_news(const fs::path& base) {
    const std::string f = (base / "open.txt").string();
    TextFile now;
    std::string why;
    const auto news = [&](const Stamp& was, const std::string& mine, bool unsaved) { why.clear(); return disk_news(f, was, mine, unsaved, now, why); };
    put(f, "one\r\ntwo\r\n");
    const Stamp was = stamp_of("one\r\ntwo\r\n");
    check("disk: as it was", news(was, "one\ntwo\n", false) == News::Nothing);
    check("disk: as it was, and yours is unsaved", news(was, "mine", true) == News::Nothing);
    check("disk: called unsaved, but it is the very text", news(was, "one\ntwo\n", true) == News::Agree);
    put(f, "one\nTWO\n");
    check("disk: changed, nothing unsaved: reload", news(was, "one\ntwo\n", false) == News::Reload && now.text == "one\nTWO\n" && now.format.eol == Eol::Lf);
    check("disk: changed, and yours is unsaved: ask", news(was, "mine", true) == News::Ask && now.stamp == stamp_of("one\nTWO\n"));
    check("disk: changed to what you have", news(was, "one\nTWO\n", true) == News::Agree);
    put(f, "one\ntwo\n");
    check("disk: only its line endings changed", news(was, "one\ntwo\n", false) == News::Agree && now.format.eol == Eol::Lf);
    put(f, std::string("\0\1\2", 3));
    check("disk: not text any more", news(was, "one\ntwo\n", false) == News::NotText && !why.empty() && now.stamp.exists, why);
    fs::remove(f);
    check("disk: gone", news(was, "one\ntwo\n", false) == News::Gone && news(was, "mine", true) == News::Gone);
    check("disk: a new file isn't gone, it was never there", news({}, "", false) == News::Nothing);
    put(f, "somebody else's");
    check("disk: a new file, and somebody made it first", news({}, "mine", true) == News::Ask && news({}, "", false) == News::Reload);
    fs::remove(f);
    fs::create_directory(f);
    check("disk: a folder in its place is left to saving", news(was, "mine", true) == News::Nothing);
    fs::remove(f);

    put(f, "abc");
    const auto g = glance(f);
    check("glance: the same while nothing happens", g == glance(f) && g != Glance{});
    put(base / "new", "abd");
    fs::rename(base / "new", f);
    check("glance: a file swapped in shows", g != glance(f));
    fs::remove(f);
    check("glance: gone is nothing", glance(f) == Glance{});
}

}  // namespace

void test_unsaved() {
    std::string tmpl = (fs::temp_directory_path() / "naomi_selftest_XXXXXX").string();
    if (!::mkdtemp(tmpl.data())) { check("a private folder", false); return; }
    const fs::path base = tmpl;
    for (const auto& [name, run] : std::vector<std::pair<const char*, void (*)(const fs::path&)>>{
             {"one", test_one_file}, {"rooms", test_rooms}, {"keeper", test_keeper}, {"news", test_news}}) {
        fs::create_directory(base / name);
        run(base / name);
    }
    fs::remove_all(base);
}
