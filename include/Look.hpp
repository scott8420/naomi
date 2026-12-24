#pragma once

// Look -- the skin. Loads resources/naomi.css (packed in the binary) and asks
// GTK for its dark variant, because the colours are drawn on a dark ground
// whatever the desktop prefers. A light palette is s002's business.
namespace naomi::look {

// Once, before the first window exists.
void install();

}  // namespace naomi::look
