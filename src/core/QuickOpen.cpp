#include "core/QuickOpen.hpp"

#include <algorithm>
#include <sstream>

namespace naomi::core {

namespace {

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return s;
}

bool in_order(const std::string& word, const std::string& s, std::size_t from) {
    std::size_t i = 0;
    for (std::size_t k = from; k < s.size() && i < word.size(); ++k) i += s[k] == word[i];
    return i == word.size();
}

bool starts_word(const std::string& s, std::size_t at) {
    return at == 0 || std::string("/_-. ").find(s[at - 1]) != std::string::npos;
}

}  // namespace

int match_score(const std::string& word, const std::string& path) {
    const auto slash = path.rfind('/');
    const std::size_t name = slash == std::string::npos ? 0 : slash + 1;
    const std::size_t size = path.size() - name;

    if (path.compare(name, std::string::npos, word) == 0) return 100;
    if (path.compare(name, word.size(), word) == 0) return size > word.size() && path[name + word.size()] == '.' ? 95 : 90;
    int best = 0;
    for (auto at = path.find(word, name); at != std::string::npos; at = path.find(word, at + 1))
        best = std::max(best, starts_word(path, at) ? 80 : 70);
    if (best) return best;
    for (auto at = path.find(word); at != std::string::npos; at = path.find(word, at + 1))
        best = std::max(best, starts_word(path, at) ? 60 : 50);
    if (best) return best;
    if (in_order(word, path, name)) return 30;
    return in_order(word, path, 0) ? 10 : 0;
}

void QuickOpen::set_files(std::vector<std::string> files) {
    m_files = std::move(files);
    m_lower.clear();
    m_lower.reserve(m_files.size());
    for (const auto& f : m_files) m_lower.push_back(lower(f));
}

std::vector<std::string> QuickOpen::find(const std::string& typed, std::size_t max) const {
    std::vector<std::string> words;
    std::istringstream in(lower(typed));
    for (std::string w; in >> w;) words.push_back(w);

    std::vector<std::pair<int, std::size_t>> hits;
    for (std::size_t i = 0; i < m_files.size(); ++i) {
        int sum = 1;
        for (const auto& w : words) {
            const int s = match_score(w, m_lower[i]);
            if (s == 0) { sum = 0; break; }
            sum += s;
        }
        if (sum) hits.emplace_back(sum, i);
        if (words.empty() && hits.size() == max) break;
    }
    const auto better = [&](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first > b.first;
        if (words.empty()) return a.second < b.second;
        const auto &x = m_files[a.second], &y = m_files[b.second];
        return x.size() != y.size() ? x.size() < y.size() : x < y;
    };
    const auto n = std::min(max, hits.size());
    std::partial_sort(hits.begin(), hits.begin() + static_cast<std::ptrdiff_t>(n), hits.end(), better);
    std::vector<std::string> out;
    for (std::size_t i = 0; i < n; ++i) out.push_back(m_files[hits[i].second]);
    return out;
}

}  // namespace naomi::core
