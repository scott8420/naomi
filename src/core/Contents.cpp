#include "core/Contents.hpp"

#include <filesystem>
#include <utility>

namespace naomi::core {

namespace {
constexpr const char* kChanged = "It has changed since, so it was left alone.";
}

Contents::Id Contents::edits(const std::string& path, const Stamp& text, std::vector<Edit> edits) {
    const Id id = "text/" + std::to_string(m_next++);
    m_records[id] = {path, text, {}, std::move(edits), false};
    return id;
}

std::optional<std::string> Contents::get(const Id& id) const {
    const auto it = m_records.find(id);
    if (it == m_records.end()) return std::nullopt;
    return it->second.replaced ? kReplaced : kFound;
}

void Contents::put(const Id& id, const std::optional<std::string>& v) {
    if (m_door && !m_door()) ++m_strays;
    const auto it = m_records.find(id);
    if (it == m_records.end() || !v) return;
    Record& r = it->second;
    const bool forward = *v == kReplaced;
    if (r.replaced == forward) return;
    Stamp made;
    std::string why;
    if (!change(r, forward, made, why)) {
        m_trouble.push_back("“" + std::filesystem::path(r.path).filename().string() + "”: " + why);
        return;
    }
    if (forward) r.after = made;
    r.replaced = forward;
    if (m_changed) m_changed();
}

bool Contents::change(const Record& r, bool forward, Stamp& made, std::string& why) {
    const auto edits = forward ? r.edits : reverse_edits(r.edits);
    const Stamp from = forward ? r.before : r.after;

    TextFile disk;
    const auto tab = m_open ? m_open(r.path) : std::nullopt;
    if (!tab && !read_text_file(r.path, disk, why)) return false;
    const std::string& text = tab ? tab->text : disk.text;
    const Stamp now = stamp_of(text);

    if (now != from) {
        // It may be there already: Ctrl+Z in the text goes back over a replace too.
        const Stamp to = forward ? r.after : r.before;
        if (!to.exists || now != to) { why = kChanged; return false; }
        made = to;
        if (!tab || !tab->unsaved) return true;
        // The file itself follows, if it is still what the replace left there.
        std::string dont_care;
        Stamp saved;
        if (read_text_file(r.path, disk, dont_care) && stamp_of(disk.text) == from && disk.stamp == tab->stamp) {
            if (write_text_file(r.path, text, tab->format, &tab->stamp, saved, why) != Save::Ok) return false;
            tab->apply({}, saved);
        } else ++m_unsaved;
        return true;
    }

    std::string changed;
    if (!apply_edits(text, edits, changed)) { why = kChanged; return false; }
    made = stamp_of(changed);
    if (tab && tab->unsaved) {
        tab->apply(edits, std::nullopt);
        ++m_unsaved;
        return true;
    }
    // The disk first: a tab must not show what could not be written.
    Stamp saved;
    const Format& format = tab ? tab->format : disk.format;
    const Stamp&  stamp  = tab ? tab->stamp : disk.stamp;
    switch (write_text_file(r.path, changed, format, &stamp, saved, why)) {
        case Save::Ok: break;
        case Save::ChangedOnDisk: why = kChanged; return false;
        default: return false;
    }
    if (tab) tab->apply(edits, saved);
    return true;
}

std::string Contents::trouble() {
    constexpr std::size_t kShown = 8;
    const auto all = std::exchange(m_trouble, {});
    std::string out;
    for (std::size_t i = 0; i < all.size() && i < kShown; ++i) out += (i ? "\n" : "") + all[i];
    if (all.size() > kShown) out += "\nand " + std::to_string(all.size() - kShown) + " more";
    return out;
}

int Contents::left_unsaved() { return std::exchange(m_unsaved, 0); }

}  // namespace naomi::core
