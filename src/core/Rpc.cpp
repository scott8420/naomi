#include "core/Rpc.hpp"

#include <charconv>

namespace naomi::core {

namespace {
constexpr std::size_t kMostHead = 8 * 1024, kMostBody = 256u * 1024 * 1024;

char low(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

// The number in "Content-Length: 12", whatever other lines are there.
std::optional<std::size_t> length_in(std::string_view head) {
    constexpr std::string_view name = "content-length:";
    while (!head.empty()) {
        const auto nl = head.find("\r\n");
        std::string_view line = head.substr(0, nl);
        head = nl == std::string_view::npos ? std::string_view{} : head.substr(nl + 2);
        if (line.size() <= name.size()) continue;
        bool same = true;
        for (std::size_t i = 0; i < name.size(); ++i) same = same && low(line[i]) == name[i];
        if (!same) continue;
        line.remove_prefix(name.size());
        while (line.starts_with(' ')) line.remove_prefix(1);
        while (line.ends_with(' ')) line.remove_suffix(1);
        std::size_t n = 0;
        const auto [end, wrong] = std::from_chars(line.data(), line.data() + line.size(), n);
        if (wrong != std::errc{} || end != line.data() + line.size() || n > kMostBody) return std::nullopt;
        return n;
    }
    return std::nullopt;
}
}  // namespace

std::string frame(const std::string& body) { return "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body; }

void Frames::feed(std::string_view bytes) {
    if (m_broken) return;
    if (m_at > 0) { m_heard.erase(0, m_at); m_at = 0; }
    m_heard += bytes;
}

std::optional<std::string> Frames::next() {
    if (m_broken) return std::nullopt;
    const std::string_view rest = std::string_view(m_heard).substr(m_at);
    const auto end = rest.substr(0, kMostHead).find("\r\n\r\n");
    if (end == std::string_view::npos) { m_broken = rest.size() >= kMostHead; return std::nullopt; }
    const auto n = length_in(rest.substr(0, end));
    if (!n) { m_broken = true; return std::nullopt; }
    if (rest.size() - end - 4 < *n) return std::nullopt;
    m_at += end + 4 + *n;
    return std::string(rest.substr(end + 4, *n));
}

}  // namespace naomi::core
