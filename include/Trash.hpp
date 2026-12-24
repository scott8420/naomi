#pragma once
#include <string>

// The desktop's Trash, for core/Files. `where` is the file inside the Trash, so
// an undo can take it out again; "" if it can't be found there.
namespace naomi {
bool to_trash(const std::string& path, std::string& where, std::string& why);
}
