#include "core/FileInfo.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <string_view>
#include <utility>

#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace naomi::core {

namespace {

constexpr std::size_t kHead = 512 * 1024;   // a photo keeps its size after its thumbnail

std::string head_of(const std::string& path) {
    std::string out;
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);   // a pipe must not hang us
    if (fd < 0) return out;
    struct stat st{};
    if (::fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
        out.resize(kHead);
        std::size_t have = 0;
        while (have < out.size()) {
            const ssize_t n = ::read(fd, out.data() + have, out.size() - have);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            have += static_cast<std::size_t>(n);
        }
        out.resize(have);
    }
    ::close(fd);
    return out;
}

std::string counted(std::uint64_t n, const std::string& one, const std::string& many) {
    return with_commas(n) + " " + (n == 1 ? one : many);
}

std::string user_name(uid_t id) {
    std::vector<char> room(16384);
    struct passwd entry{}, *found = nullptr;
    if (::getpwuid_r(id, &entry, room.data(), room.size(), &found) == 0 && found) return found->pw_name;
    return std::to_string(id);
}

std::string group_name(gid_t id) {
    std::vector<char> room(65536);
    struct group entry{}, *found = nullptr;
    if (::getgrgid_r(id, &entry, room.data(), room.size(), &found) == 0 && found) return found->gr_name;
    return std::to_string(id);
}

std::string access_words(const std::string& path, bool folder) {
    const bool r = ::access(path.c_str(), R_OK) == 0, w = ::access(path.c_str(), W_OK) == 0;
    std::string s = r && w ? "Read and write" : r ? "Read only" : w ? "Write only" : "None";
    if (!folder && ::access(path.c_str(), X_OK) == 0) s += ", and run";
    return s;
}

std::string contents_words(const std::string& folder) {
    std::uint64_t files = 0, folders = 0;
    std::error_code ec;
    fs::directory_iterator it(folder, ec);
    if (ec) return "It can't be read";
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code ignored;
        ++(it->is_directory(ignored) ? folders : files);
    }
    if (files + folders == 0) return "Nothing";
    std::string s;
    if (files) s = counted(files, "file", "files");
    if (folders) s += (s.empty() ? "" : ", ") + counted(folders, "folder", "folders");
    return s;
}

std::string ending_words(const Format& f, const TextFacts& t) {
    if (f.eol != Eol::Mixed) return eol_name(f.eol);
    std::string s;
    for (const auto& [n, name] : {std::pair(t.lf, "LF"), {t.crlf, "CRLF"}, {t.cr, "CR"}})
        if (n) s += (s.empty() ? "Mixed: " : ", ") + with_commas(n) + " " + name;
    return s;
}

bool is_makefile(const fs::path& p) {   // the ones spaces would break
    const std::string n = p.filename().string();
    return n == "Makefile" || n == "makefile" || n == "GNUmakefile" || p.extension() == ".mk";
}

InfoSection text_section(const OpenDoc& d) {
    const TextFacts t = text_facts(d.text);
    InfoSection s{"Text", {}};
    if (!d.language.empty()) s.rows.push_back({"Language", d.language});
    s.rows.push_back({"Encoding", std::string(encoding_name(d.format.encoding)) + (d.format.bom ? ", with a BOM" : "")});
    s.rows.push_back({"Line endings", ending_words(d.format, t)});
    s.rows.push_back({"Indent", indent_name(d.indent)});
    s.rows.push_back({"Lines", with_commas(t.lines)});
    s.rows.push_back({"Words", with_commas(t.words)});
    s.rows.push_back({"Characters", with_commas(t.characters)});
    s.rows.push_back({"Longest line", counted(t.longest, "character", "characters")});
    if (!d.text.empty()) s.rows.push_back({"Last line", t.final_newline ? "Ends with a newline" : "Has no newline"});
    if (d.text.starts_with("#!")) {
        std::string by = d.text.substr(2, std::min<std::size_t>(d.text.find_first_of("\r\n"), 200) - 2);
        by.erase(0, by.find_first_not_of(" \t"));
        if (!by.empty() && valid_utf8(by)) s.rows.push_back({"Runs with", by});
    }
    return s;
}

}  // namespace

Info file_info(const InfoAsk& ask) {
    Info info;
    if (ask.path.empty()) {
        if (!ask.open) return info;
        info.name = "Untitled";
        info.note = "Not saved yet.";
        info.sections.push_back(text_section(*ask.open));
        return info;
    }
    const fs::path path(ask.path);
    info.name = path.filename().empty() ? ask.path : path.filename().string();
    const std::string& name = info.name;

    struct stat link{}, st{};
    InfoSection file{"File", {}};
    if (::lstat(ask.path.c_str(), &link) != 0) {
        info.note = errno == ENOENT || errno == ENOTDIR ? "It is not on the disk any more." : "The disk won't say anything about it.";
        if (ask.open) info.sections.push_back(text_section(*ask.open));
        return info;
    }
    const bool is_link = S_ISLNK(link.st_mode);
    std::error_code ec;
    const std::string to = is_link ? fs::read_symlink(path, ec).string() : "";
    if (::stat(ask.path.c_str(), &st) != 0) {   // a link to nothing
        info.note = "The link leads to something that is not there.";
        file.rows.push_back({"Link to", to});
        info.sections.push_back(std::move(file));
        return info;
    }
    const bool folder = S_ISDIR(st.st_mode), ordinary = S_ISREG(st.st_mode);
    const std::string head = ordinary ? head_of(ask.path) : "";

    // ── What the disk says ──
    if (folder) {
        file.title = "Folder";
        file.rows.push_back({"Holds", contents_words(ask.path)});
    } else if (ordinary) {
        if (ask.type) {
            const auto [words, mime] = ask.type(name, head);
            if (!words.empty()) file.rows.push_back({"Type", words});
            if (!mime.empty() && mime != words) file.rows.push_back({"MIME type", mime});
        }
        file.rows.push_back({"Size", size_words(static_cast<std::uint64_t>(st.st_size))});
    } else {
        file.rows.push_back({"Type", S_ISFIFO(st.st_mode) ? "Pipe" : S_ISSOCK(st.st_mode) ? "Socket" : "Device"});
    }
    if (is_link) file.rows.push_back({"Link to", to});
    file.rows.push_back({"In", ask.shown_folder.empty() ? path.parent_path().string() : ask.shown_folder});
    file.rows.push_back({"Modified", time_words(st.st_mtim.tv_sec)});
    struct statx more{};
    if (::statx(AT_FDCWD, ask.path.c_str(), 0, STATX_BTIME, &more) == 0 && (more.stx_mask & STATX_BTIME) && more.stx_btime.tv_sec > 0)
        file.rows.push_back({"Created", time_words(more.stx_btime.tv_sec)});
    file.rows.push_back({"You can", access_words(ask.path, folder)});
    file.rows.push_back({"Permissions", mode_words(st.st_mode)});
    const std::string user = user_name(st.st_uid), group = group_name(st.st_gid);
    file.rows.push_back({"Owner", user == group ? user : user + ", group " + group});
    if (ordinary && st.st_nlink > 1) file.rows.push_back({"Hard links", with_commas(st.st_nlink)});
    info.sections.push_back(std::move(file));

    // ── What is in it ──
    if (const auto p = picture_facts(head)) {
        info.sections.push_back({"Picture", {{"Format", p->format}, {"Size", with_commas(p->width) + " × " + with_commas(p->height) + " pixels"}}});
        return info;
    }
    if (ask.open) {
        if (ask.open->dirty) info.note = "It has unsaved changes. The size and dates are the saved file's.";
        info.sections.push_back(text_section(*ask.open));
    } else if (ordinary) {
        TextFile t;
        std::string why;
        if (read_text_file(ask.path, t, why)) {
            const Indent indent = indent_for(editor_rules(ask.path), is_makefile(path), indents_with_tabs(t.text));
            info.sections.push_back(text_section({std::move(t.text), t.format, indent, "", false}));
        } else {
            info.note = why;
        }
    }
    return info;
}

// ── The pure halves ────────────────────────────────────────────────────────

TextFacts text_facts(const std::string& text) {
    TextFacts t;
    std::size_t line = 0;
    bool in_word = false;
    const auto ended = [&] {
        t.longest = std::max(t.longest, line);
        line = 0;
        in_word = false;
        ++t.lines;
    };
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if ((static_cast<unsigned char>(c) & 0xC0) == 0x80) continue;   // the rest of a character
        ++t.characters;
        if (c == '\n') { ++t.lf; ended(); continue; }
        if (c == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') { ++t.crlf; ++t.characters; ++i; }
            else ++t.cr;
            ended();
            continue;
        }
        if (text.compare(i, 3, "\u2029") == 0) { ended(); continue; }   // GTK starts a line there too
        ++line;
        const bool space = c == ' ' || c == '\t' || c == '\v' || c == '\f' || text.compare(i, 2, "\u00a0") == 0;
        if (!space && !in_word) ++t.words;
        in_word = !space;
    }
    t.longest = std::max(t.longest, line);
    t.final_newline = text.ends_with('\n') || text.ends_with('\r');
    return t;
}

std::optional<Picture> picture_facts(const std::string& s) {
    const auto at = [&](std::size_t i) -> std::uint64_t { return i < s.size() ? static_cast<unsigned char>(s[i]) : 0; };
    const auto big = [&](std::size_t i, int n) { std::uint64_t v = 0; for (int k = 0; k < n; ++k) v = v << 8 | at(i + static_cast<std::size_t>(k)); return v; };
    const auto little = [&](std::size_t i, int n) { std::uint64_t v = 0; for (int k = n; k-- > 0;) v = v << 8 | at(i + static_cast<std::size_t>(k)); return v; };
    const auto is = [&](std::size_t i, std::string_view what) { return s.size() >= i + what.size() && s.compare(i, what.size(), what) == 0; };

    if (is(0, "\x89PNG\r\n\x1a\n") && is(12, "IHDR") && s.size() >= 24) return Picture{"PNG", big(16, 4), big(20, 4)};
    if ((is(0, "GIF87a") || is(0, "GIF89a")) && s.size() >= 10) return Picture{"GIF", little(6, 2), little(8, 2)};
    if (is(0, "RIFF") && is(8, "WEBP") && s.size() >= 30) {
        if (is(12, "VP8 ") && is(23, "\x9d\x01\x2a")) return Picture{"WebP", little(26, 2) & 0x3FFF, little(28, 2) & 0x3FFF};
        if (is(12, "VP8L") && at(20) == 0x2F) return Picture{"WebP", (little(21, 4) & 0x3FFF) + 1, (little(21, 4) >> 14 & 0x3FFF) + 1};
        if (is(12, "VP8X")) return Picture{"WebP", little(24, 3) + 1, little(27, 3) + 1};
        return std::nullopt;
    }
    if (is(0, "BM") && s.size() >= 26 && little(14, 4) >= 40 && little(14, 4) <= 124) {
        const auto tall = static_cast<std::int32_t>(static_cast<std::uint32_t>(little(22, 4)));   // below zero: from the top down
        return Picture{"BMP", little(18, 4), static_cast<std::uint64_t>(tall < 0 ? -static_cast<std::int64_t>(tall) : tall)};
    }
    if (is(0, "\xFF\xD8\xFF")) {
        std::size_t i = 2;
        while (i + 9 < s.size()) {
            if (at(i) != 0xFF) return std::nullopt;
            const auto kind = at(i + 1);
            if (kind == 0xFF) { ++i; continue; }                                                     // padding
            if (kind == 0x01 || (kind >= 0xD0 && kind <= 0xD8)) { i += 2; continue; }                // no length
            if (kind >= 0xC0 && kind <= 0xCF && kind != 0xC4 && kind != 0xC8 && kind != 0xCC)
                return Picture{"JPEG", big(i + 7, 2), big(i + 5, 2)};
            if (kind == 0xD9 || kind == 0xDA || big(i + 2, 2) < 2) return std::nullopt;
            i += 2 + static_cast<std::size_t>(big(i + 2, 2));
        }
    }
    return std::nullopt;
}

std::string with_commas(std::uint64_t n) {
    std::string s = std::to_string(n);
    for (std::size_t i = s.size(); i > 3;) s.insert(i -= 3, ",");
    return s;
}

std::string size_words(std::uint64_t bytes) {
    const std::string exact = counted(bytes, "byte", "bytes");
    if (bytes < 1000) return exact;
    static constexpr const char* kUnits[] = {"kB", "MB", "GB", "TB", "PB", "EB"};
    double v = static_cast<double>(bytes) / 1000;
    std::size_t u = 0;
    while (v >= 999.95 && u + 1 < std::size(kUnits)) { v /= 1000; ++u; }
    char text[32];
    std::snprintf(text, sizeof text, "%.1f", v);
    return std::string(text) + " " + kUnits[u] + " (" + exact + ")";
}

std::string mode_words(unsigned mode) {
    std::string s = "rwxrwxrwx";
    for (unsigned i = 0; i < 9; ++i) if (!(mode & (0400u >> i))) s[i] = '-';
    const auto special = [&](unsigned bit, std::size_t i, char c) {
        if (mode & bit) s[i] = s[i] == 'x' ? c : static_cast<char>(c - 'a' + 'A');
    };
    special(04000, 2, 's');
    special(02000, 5, 's');
    special(01000, 8, 't');
    char octal[16];
    std::snprintf(octal, sizeof octal, "%03o", mode & 07777u);
    return s + " (" + octal + ")";
}

std::string time_words(std::int64_t seconds) {
    const auto t = static_cast<std::time_t>(seconds);
    std::tm here{};
    if (!::localtime_r(&t, &here)) return "Unknown";
    char text[128];
    const std::size_t n = std::strftime(text, sizeof text, "%x, %X", &here);
    return std::string(text, n);
}

}  // namespace naomi::core
