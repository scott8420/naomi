#include "core/Markdown.hpp"

#include <md4c.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <string_view>

namespace naomi::core {

namespace {

void escape_into(std::string& out, std::string_view s) {
    for (const char c : s) {
        switch (c) {
            case '&': out += "&amp;";  break;
            case '<': out += "&lt;";   break;
            case '>': out += "&gt;";   break;
            case '"': out += "&quot;"; break;
            default:  out += c;
        }
    }
}

// An address, inside quotes. What it holds already escaped (%20) stays so.
void address_into(std::string& out, std::string_view s) {
    static constexpr std::string_view safe = "-_.+!*(),%#@?=;:/$~";
    static constexpr char hex[] = "0123456789ABCDEF";
    for (const char c : s) {
        const auto u = static_cast<unsigned char>(c);
        if ((u >= '0' && u <= '9') || (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || safe.find(c) != std::string_view::npos) out += c;
        else if (c == '&') out += "&amp;";
        else { out += '%'; out += hex[u >> 4]; out += hex[u & 15]; }
    }
}

class Writer {
public:
    Writer(std::string_view text, int first_line) : m_text(text), m_first(first_line) {
        for (std::size_t i = 0; i < text.size(); ++i) if (text[i] == '\n') m_ends.push_back(i);
    }

    bool run() {
        MD_PARSER p{};
        p.flags = MD_DIALECT_GITHUB;
        p.enter_block = [](MD_BLOCKTYPE t, void* d, void* me) { static_cast<Writer*>(me)->enter(t, d); return 0; };
        p.leave_block = [](MD_BLOCKTYPE t, void* d, void* me) { static_cast<Writer*>(me)->leave(t, d); return 0; };
        p.enter_span  = [](MD_SPANTYPE t, void* d, void* me) { static_cast<Writer*>(me)->span(t, d, true); return 0; };
        p.leave_span  = [](MD_SPANTYPE t, void* d, void* me) { static_cast<Writer*>(me)->span(t, d, false); return 0; };
        p.text = [](MD_TEXTTYPE t, const MD_CHAR* s, MD_SIZE n, void* me) { static_cast<Writer*>(me)->words(t, {s, n}); return 0; };
        return md_parse(m_text.data(), static_cast<MD_SIZE>(m_text.size()), &p, this) == 0;
    }

    std::string      html;
    std::vector<int> lines;

private:
    // "<p" and its mark; the line is filled in by the first words inside it.
    void open_marked(const char* tag, int back = 0) {
        html += '<';
        html += tag;
        html += ' ';
        html += kLineMark;
        m_unplaced.push_back({lines.size(), back});
        lines.push_back(0);
    }

    // md4c hands the words over as pointers into the text it was given, and
    // that is the only thing that tells where they were. Some it makes itself.
    void place(std::string_view s) {
        if (m_unplaced.empty() || s.empty()) return;
        const auto at = reinterpret_cast<std::uintptr_t>(s.data()), from = reinterpret_cast<std::uintptr_t>(m_text.data());
        if (at < from || at >= from + m_text.size()) return;
        const int line = line_of(at - from);
        for (const auto& [index, back] : m_unplaced) lines[index] = std::max(m_first, line - back);
        m_unplaced.clear();
    }
    int line_of(std::size_t at) const {
        return m_first + static_cast<int>(std::lower_bound(m_ends.begin(), m_ends.end(), at) - m_ends.begin());
    }

    void enter(MD_BLOCKTYPE type, void* detail) {
        switch (type) {
            case MD_BLOCK_DOC:   break;
            case MD_BLOCK_QUOTE: html += "<blockquote>\n"; break;
            case MD_BLOCK_UL:    html += "<ul>\n"; break;
            case MD_BLOCK_OL: {
                const auto start = static_cast<MD_BLOCK_OL_DETAIL*>(detail)->start;
                html += start == 1 ? "<ol>\n" : "<ol start=\"" + std::to_string(start) + "\">\n";
                break;
            }
            case MD_BLOCK_LI: {
                const auto* d = static_cast<MD_BLOCK_LI_DETAIL*>(detail);
                open_marked("li");
                if (d->is_task) {
                    place(m_text.substr(d->task_mark_offset, 1));
                    html += " class=\"task\"><input type=\"checkbox\" disabled";
                    if (d->task_mark != ' ') html += " checked";
                }
                html += '>';
                break;
            }
            case MD_BLOCK_HR: html += "<hr>\n"; break;
            case MD_BLOCK_H: {
                const char tag[] = {'h', static_cast<char>('0' + static_cast<MD_BLOCK_H_DETAIL*>(detail)->level), 0};
                open_marked(tag);
                m_id_at = html.size();
                html += '>';
                m_heading.clear();
                m_in_heading = true;
                break;
            }
            case MD_BLOCK_CODE: {
                const auto* d = static_cast<MD_BLOCK_CODE_DETAIL*>(detail);
                open_marked("pre", d->fence_char ? 1 : 0);   // its first words are the line after the fence
                html += "><code";
                if (d->lang.text && d->lang.size > 0) {
                    html += " class=\"language-";
                    attribute(d->lang, false);
                    html += '"';
                }
                html += '>';
                break;
            }
            case MD_BLOCK_HTML:  break;
            case MD_BLOCK_P:     open_marked("p"); html += '>'; break;
            case MD_BLOCK_TABLE: html += "<table>\n"; break;
            case MD_BLOCK_THEAD: html += "<thead>\n"; break;
            case MD_BLOCK_TBODY: html += "<tbody>\n"; break;
            case MD_BLOCK_TR:    open_marked("tr"); html += '>'; break;
            case MD_BLOCK_TH:    cell("<th", detail); break;
            case MD_BLOCK_TD:    cell("<td", detail); break;
        }
    }

    void leave(MD_BLOCKTYPE type, void* detail) {
        switch (type) {
            case MD_BLOCK_DOC: case MD_BLOCK_HR: case MD_BLOCK_HTML: break;
            case MD_BLOCK_QUOTE: html += "</blockquote>\n"; break;
            case MD_BLOCK_UL:    html += "</ul>\n"; break;
            case MD_BLOCK_OL:    html += "</ol>\n"; break;
            case MD_BLOCK_LI:    html += "</li>\n"; break;
            case MD_BLOCK_H: {
                m_in_heading = false;
                std::string id = heading_id(m_heading);
                if (const int n = m_ids[id]++; n > 0) id += "-" + std::to_string(n);
                std::string put = " id=\"";
                escape_into(put, id);
                html.insert(m_id_at, put + "\"");
                html += "</h" + std::to_string(static_cast<MD_BLOCK_H_DETAIL*>(detail)->level) + ">\n";
                break;
            }
            case MD_BLOCK_CODE:  html += "</code></pre>\n"; break;
            case MD_BLOCK_P:     html += "</p>\n"; break;
            case MD_BLOCK_TABLE: html += "</table>\n"; break;
            case MD_BLOCK_THEAD: html += "</thead>\n"; break;
            case MD_BLOCK_TBODY: html += "</tbody>\n"; break;
            case MD_BLOCK_TR:    html += "</tr>\n"; break;
            case MD_BLOCK_TH:    html += "</th>\n"; break;
            case MD_BLOCK_TD:    html += "</td>\n"; break;
        }
        // Nothing in it said where it was: it stays 0, and must not take the
        // line of whatever comes next.
        if (type != MD_BLOCK_TH && type != MD_BLOCK_TD) m_unplaced.clear();
    }

    void cell(const char* tag, void* detail) {
        html += tag;
        switch (static_cast<MD_BLOCK_TD_DETAIL*>(detail)->align) {
            case MD_ALIGN_LEFT:    html += " class=\"left\""; break;
            case MD_ALIGN_CENTER:  html += " class=\"center\""; break;
            case MD_ALIGN_RIGHT:   html += " class=\"right\""; break;
            case MD_ALIGN_DEFAULT: break;
        }
        html += '>';
    }

    void span(MD_SPANTYPE type, void* detail, bool in) {
        if (type == MD_SPAN_IMG) {
            // What stands between the brackets is the alt text: plain words.
            const auto* d = static_cast<MD_SPAN_IMG_DETAIL*>(detail);
            if (in) {
                if (m_pictures++ > 0) return;
                html += "<img src=\"";
                attribute(d->src, true);
                html += "\" alt=\"";
            } else {
                if (--m_pictures > 0) return;
                html += '"';
                title(d->title);
                html += '>';
            }
            return;
        }
        if (m_pictures > 0) return;
        switch (type) {
            case MD_SPAN_EM:     html += in ? "<em>" : "</em>"; break;
            case MD_SPAN_STRONG: html += in ? "<strong>" : "</strong>"; break;
            case MD_SPAN_CODE:   html += in ? "<code>" : "</code>"; break;
            case MD_SPAN_DEL:    html += in ? "<del>" : "</del>"; break;
            case MD_SPAN_A:
                if (!in) { html += "</a>"; break; }
                html += "<a href=\"";
                attribute(static_cast<MD_SPAN_A_DETAIL*>(detail)->href, true);
                html += '"';
                title(static_cast<MD_SPAN_A_DETAIL*>(detail)->title);
                html += '>';
                break;
            default: break;   // extensions that are off
        }
    }

    void title(const MD_ATTRIBUTE& a) {
        if (!a.text || a.size == 0) return;
        html += " title=\"";
        attribute(a, false);
        html += '"';
    }

    void attribute(const MD_ATTRIBUTE& a, bool address) {
        for (int i = 0; a.text && a.substr_offsets[i] < a.size; ++i) {
            const auto from = a.substr_offsets[i], to = a.substr_offsets[i + 1];
            const std::string_view s(a.text + from, to - from);
            if (a.substr_types[i] == MD_TEXT_ENTITY) html += s;   // the browser knows them all
            else if (a.substr_types[i] == MD_TEXT_NULLCHAR) html += "\uFFFD";
            else if (address) address_into(html, s);
            else escape_into(html, s);
        }
    }

    void words(MD_TEXTTYPE type, std::string_view s) {
        place(s);
        if (m_in_heading && type != MD_TEXT_HTML) m_heading += type == MD_TEXT_SOFTBR || type == MD_TEXT_BR ? " " : std::string(s);
        switch (type) {
            case MD_TEXT_NULLCHAR: html += "\uFFFD"; break;
            case MD_TEXT_BR:       html += m_pictures ? " " : "<br>\n"; break;
            case MD_TEXT_SOFTBR:   html += m_pictures ? ' ' : '\n'; break;
            case MD_TEXT_ENTITY:   html += s; break;
            case MD_TEXT_HTML:     if (m_pictures) escape_into(html, s); else html += s; break;
            default:               escape_into(html, s);
        }
    }

    struct Unplaced { std::size_t index; int back; };

    std::string_view           m_text;
    int                        m_first;
    std::vector<std::size_t>   m_ends;       // where each line ends
    std::vector<Unplaced>      m_unplaced;   // opened, and no words yet
    std::map<std::string, int> m_ids;        // the headings so far
    std::string                m_heading;
    std::size_t                m_id_at = 0;
    bool                       m_in_heading = false;
    int                        m_pictures = 0;   // inside how many ![...]
};

// "---", some "name: value" lines, "---", at the very top: notes for a program,
// which Markdown would take for a rule and a heading. Where the rest starts, or 0.
std::size_t front_matter(const std::string& t) {
    const auto dashes = [&](std::size_t at) {
        return t.compare(at, 3, "---") == 0 && (at + 3 == t.size() || t[at + 3] == '\n' || t[at + 3] == '\r');
    };
    if (!dashes(0)) return 0;
    std::size_t at = t.find('\n');
    if (at == std::string::npos) return 0;
    const std::size_t first = ++at;
    const auto end = t.find('\n', first), colon = t.find(':', first);
    if (colon == std::string::npos || colon == first || colon > end) return 0;
    while (at < t.size() && !dashes(at)) {
        const auto next = t.find('\n', at);
        if (next == std::string::npos) return 0;   // not finished: it may be a rule after all
        at = next + 1;
    }
    if (at >= t.size()) return 0;
    const auto next = t.find('\n', at);
    return next == std::string::npos ? t.size() : next + 1;
}

}  // namespace

std::string escape_html(const std::string& text) {
    std::string out;
    escape_into(out, text);
    return out;
}

std::string heading_id(const std::string& heading) {
    std::string out;
    for (const char c : heading) {
        const auto u = static_cast<unsigned char>(c);
        if (u >= 'A' && u <= 'Z') out += static_cast<char>(c + 32);
        else if ((u >= 'a' && u <= 'z') || (u >= '0' && u <= '9') || c == '-' || c == '_' || u >= 0x80) out += c;
        else if (c == ' ') out += '-';
    }
    return out;
}

Page markdown_page(const std::string& text) {
    Page page;
    page.total = 1 + static_cast<int>(std::count(text.begin(), text.end(), '\n'));
    const std::size_t from = front_matter(text);
    const int first = 1 + static_cast<int>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(from), '\n'));

    Writer w(std::string_view(text).substr(from), first);
    if (from > 0) {
        w.html = std::string("<pre class=\"front\" ") + kLineMark + "><code>";
        escape_into(w.html, std::string_view(text).substr(0, from));
        w.html += "</code></pre>\n";
        w.lines.push_back(1);
    }
    if (!w.run()) {   // it ran out of memory: the plain text is better than nothing
        page.html = "<pre>" + escape_html(text) + "</pre>";
        return page;
    }
    page.html = std::move(w.html);
    page.lines = std::move(w.lines);
    return page;
}

}  // namespace naomi::core
