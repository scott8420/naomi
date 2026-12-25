#include "core/PaletteShelf.hpp"

#include "core/Palette.hpp"
#include "core/TextFile.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>

namespace fs = std::filesystem;

namespace naomi::core {

const std::vector<ShelfItem>& shipped_palettes() {
    static const std::vector<ShelfItem> list = {
        {"dusk", "Dusk"}, {"harbor", "Harbor"}, {"midnight", "Midnight"}, {"forest", "Forest"},
        {"ember", "Ember"}, {"graphite", "Graphite"}, {"ink", "Ink"},
        {"morning", "Morning", true}, {"sky", "Sky", true}, {"sand", "Sand", true}, {"silver", "Silver", true},
    };
    return list;
}

bool is_shipped(const std::string& id) {
    const auto& all = shipped_palettes();
    return std::any_of(all.begin(), all.end(), [&](const auto& p) { return p.id == id; });
}

std::string my_palette_file(const std::string& dir, const std::string& id) {
    if (!id.ends_with(".css") || id.starts_with(".") || id.find('/') != std::string::npos) return "";
    return (fs::path(dir) / id).string();
}

std::vector<ShelfItem> my_palettes(const std::string& dir) {
    std::vector<ShelfItem> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string id = it->path().filename().string();
        std::error_code gone;
        if (my_palette_file(dir, id).empty() || !fs::is_regular_file(it->path(), gone)) continue;
        std::ifstream f(it->path(), std::ios::binary);
        std::string top(4096, '\0');   // the title is in the first lines
        f.read(top.data(), static_cast<std::streamsize>(top.size()));
        top.resize(static_cast<std::size_t>(f.gcount()));
        std::string title = palette_title(top);
        if (title.empty() || title.size() > 60 || !valid_utf8(title)) title = it->path().stem().string();
        out.push_back({id, title});
    }
    std::map<std::string, int> seen;
    for (const auto& p : out) ++seen[p.title];
    for (auto& p : out)
        if (seen[p.title] > 1) p.title += "  (" + p.id + ")";
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.title < b.title; });
    return out;
}

std::string copy_palette(const std::string& dir, const ShelfItem& shipped, const std::string& css, std::string& why) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) { why = "The folder " + dir + " could not be made: " + ec.message() + "."; return ""; }

    for (int n = 1; n < 1000; ++n) {
        const std::string tail = n == 1 ? "" : std::to_string(n);
        const std::string id = "my-" + shipped.id + (n == 1 ? "" : "-" + tail) + ".css";
        const std::string path = my_palette_file(dir, id);
        std::string text = css;
        const std::string old = "Naomi palette: " + shipped.title;
        if (const auto at = text.find(old); at != std::string::npos)
            text.replace(at, old.size(), "Naomi palette: My " + shipped.title + (n == 1 ? "" : " " + tail));

        if (fs::symlink_status(path, ec).type() != fs::file_type::not_found) {
            TextFile there;
            std::string ignored;
            if (read_text_file(path, there, ignored) && there.text == text) return id;
            continue;
        }
        const Stamp nothing;   // "there is no such file": checked again at the write
        Stamp now;
        switch (write_text_file(path, text, {}, &nothing, now, why)) {
            case Save::Ok:            return id;
            case Save::ChangedOnDisk: continue;
            default:                  return "";
        }
    }
    why = "There are too many copies already in " + dir + ".";
    return "";
}

}  // namespace naomi::core
