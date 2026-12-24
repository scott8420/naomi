#pragma once
#include "core/Lsp.hpp"
#include "json.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

// What Lsp.cpp, Lsp_answers.cpp and Lsp_offers.cpp share, and nobody else: reading JSON that may be
// anything at all, and places in a text.
namespace naomi::core {

using nlohmann::json;

inline std::string dumped(const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); }

// Whatever is not there, or is something else than it should be, is `otherwise`.
inline std::string words(const json& j, const char* key) {
    const auto it = j.is_object() ? j.find(key) : j.end();
    return j.is_object() && it != j.end() && it->is_string() ? it->get<std::string>() : "";
}
inline long long number(const json& j, const char* key, long long otherwise) {
    const auto it = j.is_object() ? j.find(key) : j.end();
    return j.is_object() && it != j.end() && it->is_number_integer() ? it->get<long long>() : otherwise;
}
inline const json& part(const json& j, const char* key) {
    static const json nothing;
    if (!j.is_object()) return nothing;
    const auto it = j.find(key);
    return it == j.end() ? nothing : *it;
}

inline bool starts_char(char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }

// Places in a text, from what a server says to characters from its start.
class Ruler {
public:
    Ruler(const std::string& text, Units units) : m_text(text), m_units(units) {
        m_lines.push_back({0, 0});
        int chars = 0;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (starts_char(text[i])) ++chars;
            if (text[i] == '\n') m_lines.push_back({i + 1, chars});
        }
        m_chars = chars;
    }
    int chars() const { return m_chars; }
    char byte_before(int at) const {   // on its line; 0 at the start of one
        auto line = std::upper_bound(m_lines.begin(), m_lines.end(), at, [](int a, const auto& l) { return a < l.second; });
        if (line == m_lines.begin()) return 0;
        auto [i, chars] = *--line;
        if (chars >= at) return 0;
        for (; chars < at && i < m_text.size(); ++chars) do ++i; while (i < m_text.size() && !starts_char(m_text[i]));
        return m_text[i - 1];
    }
    struct Spot { int at = 0, line = 0; std::size_t byte = 0; };
    Spot spot(const json& position) const {
        const auto line = number(position, "line", 0), across = number(position, "character", 0);
        if (line < 0) return {0, 0, 0};
        if (line >= static_cast<long long>(m_lines.size())) return {m_chars, static_cast<int>(m_lines.size()) - 1, m_text.size()};
        const auto [byte, chars] = m_lines[static_cast<std::size_t>(line)];
        int at = chars;
        long long gone = 0;
        std::size_t i = byte;
        while (i < m_text.size() && m_text[i] != '\n' && gone < across) {
            const std::size_t start = i;
            do ++i; while (i < m_text.size() && !starts_char(m_text[i]));
            gone += wide(i - start);
            ++at;
        }
        return {at, static_cast<int>(line), i};
    }
    // The other way: a character from the start, as the server would say it.
    json position(int at) const {
        auto line = std::upper_bound(m_lines.begin(), m_lines.end(), at, [](int a, const auto& l) { return a < l.second; });
        if (line != m_lines.begin()) --line;
        auto [i, chars] = *line;
        long long across = 0;
        for (; chars < at && i < m_text.size() && m_text[i] != '\n'; ++chars) {
            const std::size_t start = i;
            do ++i; while (i < m_text.size() && !starts_char(m_text[i]));
            across += wide(i - start);
        }
        return {{"line", line - m_lines.begin()}, {"character", across}};
    }
    int begin(int line) const { return m_lines[static_cast<std::size_t>(line)].second; }
    int end(int line) const {   // before its line end
        return static_cast<std::size_t>(line) + 1 < m_lines.size() ? m_lines[static_cast<std::size_t>(line) + 1].second - 1 : m_chars;
    }

private:
    long long wide(std::size_t bytes) const { return m_units == Units::Utf32 ? 1 : m_units == Units::Utf8 ? static_cast<long long>(bytes) : bytes == 4 ? 2 : 1; }

    const std::string& m_text;
    Units              m_units;
    std::vector<std::pair<std::size_t, int>> m_lines;   // where each starts: its byte, its character
    int                m_chars = 0;
};

// ── Lsp_answers.cpp ────────────────────────────────────────────────────────
json question(const Lsp::Question& q, const std::string& text, Units units);    // its "params"
const char* method_of(Lsp::Wish w);
// As a server would answer Wish::Name, from the text alone: the word there, or none.
json word_at(int at, const std::string& text, Units units);
// Lsp_offers.cpp: `result` of such an answer, about `text`.
std::vector<Offer> read_offers(const json& result, const Lsp::Question& q, const std::string& text, Units units);
// `message`: the whole answer. What is in a file: from `text_of`, or else from the disk.
void read_answer(const json& message, const Lsp::Question& q, Units units, const std::string& folder, const TextOf& text_of, Lsp::Answer& out);

}  // namespace naomi::core
