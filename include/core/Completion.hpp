#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// core/Completion -- what could be written next: when to ask for it, which of the
// answers still fit what has been typed since, and what taking one writes. The
// server's side is core/Lsp, the list on the screen is OfferBox, and the two meet in
// EditorPane_offers.cpp.
//
// It offers and never insists: nothing is written unless it is taken.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

enum class OfferKind { Function, Type, Variable, Member, Value, Word, Space, File, Other };   // Value: an enum's, a constant

struct Offer {
    OfferKind   kind = OfferKind::Other;
    std::string name;                        // what typing is held against
    std::string shown;                       // the same, or with what it is in: "std::sort"
    std::string more;                        // what follows it: "(int a, int b) const"
    std::string type;                        // what it is, or gives back
    std::string words;                       // its comment
    std::string put;                         // what is written in the word's place
    std::string adds;                        // lines that are needed too: "#include <string>\n"; "" for none
    int         adds_at = 0;                 // and where: characters from the start of the text, before the word
    int         adds_over = 0;               // characters there that go: lines that are in `adds` again
    std::string adds_what;                   // in a word or two, for people: "#include <string>"
    int         others = 0;                  // of the same name, with other arguments
    bool        old = false;                 // its author says not to use it any more
    bool operator==(const Offer&) const = default;
};

// ── When ───────────────────────────────────────────────────────────────────
struct Wanted {
    int  length = 0;                         // of what is written of it already: characters before the caret
    bool now = false;                        // is this a moment to offer something, without being asked?
};
// `before`: the line, up to the caret. `leads`: what a name is awaited after (Server::leads);
// `letters`: what else it may have in it (Server::letters).
// Nothing: no name can come here, as inside a number.
std::optional<Wanted> wanted_at(std::string_view before, const std::vector<std::string>& leads, std::string_view letters = {});
// Is that a shell's "$NAME", which means something inside a string, too?
bool after_dollar(std::string_view before);

// ── Which ──────────────────────────────────────────────────────────────────
// Does `typed` fit: 0 it starts like that, 1 but for capitals, 2 the letters start its
// parts ("pb": push_back, "gTa": getTabAt); -1 no.
int fits(std::string_view name, std::string_view typed);
// Those that do, the best first, else in the server's order. None if all there is is written already.
std::vector<int> sift(const std::vector<Offer>& all, std::string_view typed);

// ── What ───────────────────────────────────────────────────────────────────
struct Taken {
    std::string put;
    int         caret = 0;                   // in it, in characters
    int         over = 0;                    // characters after the caret that go: they are in `put` already
    bool        closes = false;              // the ")" after the caret is ours: typing one steps over it
};
// `before`: the line up to where the word starts; `after`: from the caret on.
Taken taken(const Offer& o, std::string_view before, std::string_view after);

}  // namespace naomi::core
