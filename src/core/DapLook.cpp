#include "DapLook.hpp"
#include "LspJson.hpp"

#include <string_view>

namespace naomi::core {

namespace {
constexpr char kScript[] =
#include "DapLook.py.inc"   // made of DapLook.py by CMake
    ;

// Nothing in it that gdb's prompt could take for something else.
std::string hex(std::string_view s) {
    std::string out;
    out.reserve(s.size() * 2);
    for (const char c : s) {
        out += "0123456789abcdef"[static_cast<unsigned char>(c) >> 4];
        out += "0123456789abcdef"[static_cast<unsigned char>(c) & 15];
    }
    return out;
}

void read_rows(const json& list, int depth, std::vector<Dap::Var>& out) {
    using Kind = Dap::Var::Kind;
    if (!list.is_array()) return;
    for (const auto& n : list) {
        if (!n.is_object()) continue;
        const std::string kind = words(n, "s");
        Dap::Var v{words(n, "n"), words(n, "v"), words(n, "t"), words(n, "p"),
                   kind == "watch" ? Kind::Watch : kind == "late" ? Kind::Late : kind == "returned" ? Kind::Returned : Kind::Here, depth};
        v.wrong = n.contains("e");
        v.opens = n.contains("k");
        v.open = n.contains("c");
        const std::string path = v.path;
        out.push_back(std::move(v));
        read_rows(part(n, "c"), depth + 1, out);
        if (n.contains("m")) out.push_back({"", "", "", path, Kind::More, depth + 1});
    }
}
}  // namespace

std::string look_setup() { return "python exec(bytes.fromhex('" + hex({kScript, sizeof kScript - 1}) + "').decode())"; }

std::string look_request(const Dap::Look& what) {
    return "python naomi_look('" + hex(dumped({{"watches", what.watches}, {"open", what.open}})) + "')";
}

std::optional<std::vector<Dap::Var>> read_look(const std::string& printed) {
    // gdb may have had something to say first.
    constexpr std::string_view mark = "\nnaomi:";
    const auto at = printed.rfind(mark);
    if (at == std::string::npos) return std::nullopt;
    const json rows = json::parse(printed.begin() + static_cast<std::ptrdiff_t>(at + mark.size()), printed.end(), nullptr, false);
    if (!rows.is_array()) return std::nullopt;
    std::vector<Dap::Var> out;
    read_rows(rows, 0, out);
    return out;
}

void compare_vars(std::vector<Dap::Var>& rows, const SeenVars& before, SeenVars& now) {
    for (auto& v : rows) {
        if (v.wrong || v.kind == Dap::Var::Kind::Late || v.kind == Dap::Var::Kind::More || v.kind == Dap::Var::Kind::Returned) continue;
        const auto was = before.find(v.path);
        v.changed = was != before.end() && was->second != v.value;
        now[v.path] = v.value;
    }
}

}  // namespace naomi::core
