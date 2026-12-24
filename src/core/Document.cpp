#include "core/Document.hpp"

#include <filesystem>

namespace fs = std::filesystem;

namespace naomi::core {

std::string doc_display_name(const DocState& d) {
    if (d.path.empty()) return "Untitled";
    return fs::path(d.path).filename().string();
}

std::string window_title(const std::string& app, const DocState& d) {
    if (!d.open) return app;
    return std::string(d.dirty ? "• " : "") + doc_display_name(d) + " — " + app;
}

const std::vector<std::string>& doc_actions() {
    static const std::vector<std::string> k = {"save", "save-as", "close", "find", "replace", "find-next", "find-prev", "format", "show-preview",
                                               "comment", "duplicate-down", "duplicate-up", "go-to-line", "language"};
    return k;
}

}  // namespace naomi::core
