#pragma once
#include <cstddef>
#include <string>
#include <vector>

// core/QuickOpen -- type part of a name, get the file you meant.
//
// Words are separate ("shell bind" finds src/Shell_bindings.cpp) and all must
// match. The start of the name beats the middle of it, the name beats the
// folder, and letters merely in order ("shbi") come last. Capitals don't matter.
namespace naomi::core {

// Higher is better; 0 is no match. Both already in small letters.
int match_score(const std::string& word, const std::string& path);

class QuickOpen {
public:
    void set_files(std::vector<std::string> files);
    std::size_t size() const { return m_files.size(); }
    // Best first. Nothing typed: the list as it was given.
    std::vector<std::string> find(const std::string& typed, std::size_t max = 50) const;

private:
    std::vector<std::string> m_files, m_lower;
};

}  // namespace naomi::core
