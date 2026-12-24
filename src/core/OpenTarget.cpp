#include "core/OpenTarget.hpp"

#include <charconv>
#include <filesystem>

namespace naomi::core {

namespace {

// Takes ":123" off the end of `s`. False when there isn't one.
bool take_number(std::string& s, int& n) {
    const auto colon = s.rfind(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 == s.size()) return false;
    const char* first = s.data() + colon + 1;
    const char* last = s.data() + s.size();
    if (*first < '0' || *first > '9') return false;
    int v = 0;
    const auto r = std::from_chars(first, last, v);
    if (r.ec != std::errc{} || r.ptr != last) return false;
    n = v;
    s.resize(colon);
    return true;
}

}  // namespace

OpenTarget parse_target(const std::string& arg, const Exists& exists) {
    if (exists(arg)) return {arg, 0, 0};
    std::string s = arg;
    if (s.size() > 1 && s.back() == ':') s.pop_back();   // grep -n, compilers
    int last = 0, before = 0;
    if (!take_number(s, last)) return {arg, 0, 0};
    if (exists(s) || !take_number(s, before)) return {s, last, 0};
    return {s, before, last};
}

std::vector<std::string> absolute_args(const std::vector<std::string>& args, const std::string& cwd) {
    std::vector<std::string> out;
    bool only_files = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (i == 0 || a.empty()) { out.push_back(a); continue; }
        if (!only_files && a == "--") { only_files = true; out.push_back(a); continue; }
        if (!only_files && (a[0] == '-' || a.find("://") != std::string::npos)) { out.push_back(a); continue; }
        out.push_back((std::filesystem::path(cwd) / a).string());
    }
    return out;
}

std::string tidy_path(const std::string& path) {
    const std::filesystem::path p(path);
    std::error_code ec;
    const auto folder = std::filesystem::canonical(p.parent_path(), ec);
    return ec || p.filename().empty() ? path : (folder / p.filename()).string();
}

}  // namespace naomi::core
