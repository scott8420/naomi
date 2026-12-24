#pragma once
#include <glib.h>
#include <string>

// A file name as it can be shown: names on disk are bytes, labels want UTF-8.
namespace naomi {
inline std::string shown(const std::string& name) {
    char* s = g_filename_display_name(name.c_str());
    std::string out(s);
    g_free(s);
    return out;
}
}
