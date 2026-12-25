#pragma once
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/PaletteShelf -- which palettes there are. Shipped ones live in the
// binary (resources/palettes/<id>.css) and can't be broken. Yours are the .css
// files in ~/.config/naomi/palettes. The caller says where that is.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

struct ShelfItem {
    std::string id;       // shipped: "dusk". Yours: the file's name, "my-dusk.css"
    std::string title;
    bool        light = false;   // told of the shipped ones only: the menu keeps them apart
    bool operator==(const ShelfItem&) const = default;
};

const std::vector<ShelfItem>& shipped_palettes();   // the dark ones, then the light; the first is the default
bool is_shipped(const std::string& id);

// Yours, by title. A file without a title is called by its name; two with the
// same title get their file names added.
std::vector<ShelfItem> my_palettes(const std::string& dir);

// The file behind one of yours; "" if the id is not a plain file name.
std::string my_palette_file(const std::string& dir, const std::string& id);

// "Edit palette" on a shipped one: a copy of `css` called "My Dusk" goes in
// `dir` under a name nothing has yet. An untouched copy already there is used
// again. No file is ever overwritten. "" with a sentence in `why` if it fails.
std::string copy_palette(const std::string& dir, const ShelfItem& shipped, const std::string& css, std::string& why);

}  // namespace naomi::core
