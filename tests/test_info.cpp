#include "core/FileInfo.hpp"
#include "selftest.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

// What the info panel says of a file: its text counted, its picture's size, what
// the disk knows of it. And that looking at odd things does no harm.

namespace core = naomi::core;
namespace fs = std::filesystem;

namespace {

void spill(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }

std::string row(const core::Info& info, const std::string& section, const std::string& name) {
    for (const auto& s : info.sections) if (s.title == section) for (const auto& r : s.rows) if (r.name == name) return r.value;
    return "-";
}

core::Info look(const fs::path& p) { return core::file_info({p.string(), "", nullptr, {}}); }

void test_text() {
    const auto t = core::text_facts("one two\n  three\u00e9 \n");
    check("info: lines as the editor numbers them", t.lines == 3 && t.lf == 2 && t.final_newline);
    check("info: words and characters", t.words == 3 && t.characters == 18 && t.longest == 9, std::to_string(t.characters) + " " + std::to_string(t.longest));
    const auto none = core::text_facts("");
    check("info: an empty text", none.lines == 1 && none.words == 0 && none.characters == 0 && none.longest == 0 && !none.final_newline);
    const auto mixed = core::text_facts("a\r\nb\nc\rd");
    check("info: every kind of line end", mixed.lines == 4 && mixed.crlf == 1 && mixed.lf == 1 && mixed.cr == 1 && mixed.words == 4 && mixed.characters == 8 && !mixed.final_newline);
    check("info: a word doesn't cross a line", core::text_facts("ab\ncd").words == 2 && core::text_facts("ab\u2029cd").lines == 2);
}

void test_words() {
    check("info: commas", core::with_commas(0) == "0" && core::with_commas(999) == "999" && core::with_commas(1000) == "1,000" && core::with_commas(1234567) == "1,234,567");
    check("info: sizes", core::size_words(1) == "1 byte" && core::size_words(999) == "999 bytes" && core::size_words(12345) == "12.3 kB (12,345 bytes)" &&
          core::size_words(999960) == "1.0 MB (999,960 bytes)", core::size_words(12345) + " " + core::size_words(999960));
    check("info: the largest size there is", core::size_words(UINT64_MAX).starts_with("18.4 EB"), core::size_words(UINT64_MAX));
    check("info: permissions", core::mode_words(0100644) == "rw-r--r-- (644)" && core::mode_words(0755) == "rwxr-xr-x (755)" && core::mode_words(0) == "--------- (000)" &&
          core::mode_words(04755) == "rwsr-xr-x (4755)" && core::mode_words(01777) == "rwxrwxrwt (1777)" && core::mode_words(02644) == "rw-r-Sr-- (2644)");
}

void test_pictures() {
    using namespace std::string_literals;
    const auto is = [](const std::string& bytes, const std::string& format, std::uint64_t w, std::uint64_t h) {
        const auto p = core::picture_facts(bytes);
        check("info: a " + format + "'s size", p && p->format == format && p->width == w && p->height == h,
              p ? std::to_string(p->width) + "x" + std::to_string(p->height) : "none");
        bool harm = false;   // cut short anywhere: no size, or the right one
        for (std::size_t n = 0; n < bytes.size(); ++n)
            if (const auto part = core::picture_facts(bytes.substr(0, n)); part && (part->width != w || part->height != h)) harm = true;
        check("info: a " + format + " cut short", !harm);
    };
    is("\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR\0\0\x04\x4c\0\0\x02\xf8\x08\x06"s, "PNG", 1100, 760);
    is("GIF89a\x0a\0\x2c\x01\0"s, "GIF", 10, 300);
    is("\xFF\xD8\xFF\xE0\0\x04zz\xFF\xFF\xC4\0\x03z\xFF\xC2\0\x11\x08\x01\x02\x03\x04\x03"s, "JPEG", 0x304, 0x102);
    is("RIFF\0\0\0\0WEBPVP8 \0\0\0\0\0\0\0\x9d\x01\x2a\x40\x01\xf0\0"s, "WebP", 320, 240);
    is("RIFF\0\0\0\0WEBPVP8X\x0a\0\0\0\0\0\0\0\x3f\x01\0\xef\0\0"s, "WebP", 320, 240);
    is("RIFF\0\0\0\0WEBPVP8L\0\0\0\0\x2f\x3f\xc1\x3b\0\0\0\0\0\0"s, "WebP", 320, 240);
    is("BM"s + std::string(12, '\0') + "\x28\0\0\0\x20\0\0\0\xf0\xff\xff\xff"s, "BMP", 32, 16);
    check("info: not pictures", !core::picture_facts("") && !core::picture_facts("BMW is a car, and this is a sentence") && !core::picture_facts("\xFF\xD8\xFF\xD9"s) &&
          !core::picture_facts("\xFF\xD8\xFF\xE0\0\0\0\0\0\0\0\0\0\0"s));
}

void test_files(const fs::path& r) {
    spill(r / "run.sh", "#!/usr/bin/env bash\r\necho hi\r\n");
    ::chmod((r / "run.sh").c_str(), 0755);
    auto i = look(r / "run.sh");
    check("info: a script", i.name == "run.sh" && i.note.empty() && row(i, "File", "Size") == "30 bytes" && row(i, "File", "Permissions") == "rwxr-xr-x (755)" &&
          row(i, "File", "In") == r.string() && row(i, "File", "You can") == "Read and write, and run" && row(i, "Text", "Runs with") == "/usr/bin/env bash" &&
          row(i, "Text", "Line endings") == "CRLF" && row(i, "Text", "Encoding") == "UTF-8" && row(i, "Text", "Lines") == "3", row(i, "File", "Size"));
    check("info: dates", row(i, "File", "Modified").size() > 6 && row(i, "File", "Owner") != "-");
    spill(r / "mixed", "a\r\nb\nc\n");
    check("info: mixed line ends are counted", row(look(r / "mixed"), "Text", "Line endings") == "Mixed: 2 LF, 1 CRLF", row(look(r / "mixed"), "Text", "Line endings"));
    spill(r / ".editorconfig", "root = true\n[*.c]\nindent_style = space\nindent_size = 2\n");
    spill(r / "x.c", "");
    check("info: the project's indent, and an empty file", row(look(r / "x.c"), "Text", "Indent") == "2 spaces" && row(look(r / "x.c"), "File", "Size") == "0 bytes" &&
          row(look(r / "x.c"), "Text", "Last line") == "-");
    spill(r / "Makefile", "all:\n");
    check("info: a Makefile has tabs", row(look(r / "Makefile"), "Text", "Indent") == "Tabs");

    spill(r / "data", std::string("\0\1\2\3", 4));
    i = look(r / "data");
    check("info: not text says why", !i.note.empty() && i.sections.size() == 1, i.note);
    spill(r / "dot.gif", std::string("GIF89a\x01\0\x01\0", 10));
    i = look(r / "dot.gif");
    check("info: a picture is no broken text", i.note.empty() && row(i, "Picture", "Size") == "1 × 1 pixels");

    fs::create_directories(r / "sub/deep");
    spill(r / "sub/one", "1");
    i = look(r / "sub");
    check("info: a folder", row(i, "Folder", "Holds") == "1 file, 1 folder" && i.sections.size() == 1, row(i, "Folder", "Holds"));
    check("info: an empty one", row(look(r / "sub/deep"), "Folder", "Holds") == "Nothing");
    check("info: the top of the disk", look("/").name == "/");

    fs::create_symlink("run.sh", r / "link");
    fs::create_symlink("nowhere", r / "dead");
    fs::create_symlink("loop", r / "loop");
    i = look(r / "link");
    check("info: a link", row(i, "File", "Link to") == "run.sh" && row(i, "File", "Size") == "30 bytes");
    check("info: a link to nothing", !look(r / "dead").note.empty() && row(look(r / "dead"), "File", "Link to") == "nowhere" && !look(r / "loop").note.empty());
    fs::create_hard_link(r / "mixed", r / "again");
    check("info: hard links", row(look(r / "again"), "File", "Hard links") == "2");
    ::mkfifo((r / "pipe").c_str(), 0600);
    check("info: a pipe doesn't hang it", row(look(r / "pipe"), "File", "Type") == "Pipe");
    check("info: a file that is gone", !look(r / "nope").note.empty() && look(r / "nope").sections.empty());
    check("info: nothing selected", core::file_info({}) == core::Info{});

    const auto before = fs::last_write_time(r / "x.c");
    core::InfoAsk ask{(r / "x.c").string(), "~/src", std::make_shared<const core::OpenDoc>(core::OpenDoc{"int a;\nint b;", {}, {}, "C", true}), {}};
    ask.type = [](const std::string& name, const std::string&) { return std::pair(name + "!", std::string("text/x")); };
    i = core::file_info(ask);
    check("info: an open file is counted as typed", row(i, "Text", "Words") == "4" && row(i, "Text", "Language") == "C" && row(i, "File", "Size") == "0 bytes" && !i.note.empty());
    check("info: what the desktop calls it, where the Shell says it is", row(i, "File", "Type") == "x.c!" && row(i, "File", "MIME type") == "text/x" && row(i, "File", "In") == "~/src");
    ask.path.clear();
    i = core::file_info(ask);
    check("info: never saved", i.name == "Untitled" && row(i, "Text", "Lines") == "2" && i.sections.size() == 1);
    check("info: looking changes nothing", fs::last_write_time(r / "x.c") == before && fs::file_size(r / "x.c") == 0);
}

}  // namespace

void test_info() {
    test_text();
    test_words();
    test_pictures();
    const auto root = fs::canonical(fs::temp_directory_path()) / ("naomi_selftest_info_" + std::to_string(::getpid()));
    fs::remove_all(root);
    fs::create_directories(root);
    test_files(root);
    fs::remove_all(root);
}
