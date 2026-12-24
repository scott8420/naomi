#pragma once
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// ─────────────────────────────────────────────────────────────────────────────
// core/Rpc -- how a language server (LSP) and a debugger (DAP) put one message
// after another on a pipe: "Content-Length: 12\r\n\r\n" and then that many bytes of
// JSON. What the messages say is core/Lsp's.
// ─────────────────────────────────────────────────────────────────────────────
namespace naomi::core {

std::string frame(const std::string& body);

// Feed it what comes, cut anywhere; take the messages out one by one.
class Frames {
public:
    void feed(std::string_view bytes);
    std::optional<std::string> next();
    // It said something that is no message, or one too big to be meant. There is no
    // finding the next one after that, so nothing more comes out.
    bool broken() const { return m_broken; }

private:
    std::string m_heard;
    std::size_t m_at = 0;       // what is before it has been taken out
    bool        m_broken = false;
};

}  // namespace naomi::core
