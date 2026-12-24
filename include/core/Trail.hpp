#pragma once
#include <optional>
#include <string>
#include <utility>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Trail -- the way back: the places that were jumped away from, as a browser
// keeps its pages. A place is a file and a line in it, as it was at the time.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

class Trail {
public:
    struct Place {
        std::string path;
        int         line = 1, column = 1;
        bool same_line(const Place& o) const { return path == o.path && line == o.line; }
        bool operator==(const Place&) const = default;
    };

    void leave(Place from) {                    // a jump, from here. There is no going forward after it
        m_ahead.clear();
        push(m_behind, std::move(from));
    }
    std::optional<Place> back(const Place& here)    { return go(m_behind, m_ahead, here); }
    std::optional<Place> forward(const Place& here) { return go(m_ahead, m_behind, here); }
    void moved(const std::string& from, const std::string& to) {   // a file was renamed
        for (auto* side : {&m_behind, &m_ahead}) for (auto& p : *side) if (p.path == from) p.path = to;
    }

private:
    static constexpr std::size_t kMost = 100;
    static void push(std::vector<Place>& to, Place p) {
        if (p.path.empty()) return;             // not saved yet: there is no way back to it
        if (!to.empty() && to.back().same_line(p)) to.pop_back();
        to.push_back(std::move(p));
        if (to.size() > kMost) to.erase(to.begin());
    }
    static std::optional<Place> go(std::vector<Place>& from, std::vector<Place>& to, const Place& here) {
        while (!from.empty() && from.back().same_line(here)) from.pop_back();   // already there
        if (from.empty()) return std::nullopt;
        const Place p = std::move(from.back());
        from.pop_back();
        push(to, here);
        return p;
    }

    std::vector<Place> m_behind, m_ahead;       // the nearest last
};

}  // namespace naomi::core
