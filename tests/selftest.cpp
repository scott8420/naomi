// naomi_selftest -- the headless core harness. No display, no GTK.
//   ./build.sh && ./build/naomi_selftest
#include "selftest.hpp"

#include <iostream>

namespace { int g_pass = 0, g_fail = 0, g_skip = 0; }

void check(const std::string& name, bool ok, const std::string& detail) {
    ++(ok ? g_pass : g_fail);
    std::cout << (ok ? "  PASS  " : "  FAIL  ") << name;
    if (!detail.empty()) std::cout << "  (" << detail << ")";
    std::cout << "\n";
}

void skip(const std::string& name, const std::string& because) {
    ++g_skip;
    std::cout << "  SKIP  " << name << "  (" << because << ")\n";
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--server") return fake_server(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--gdb") return fake_gdb(argv[2]);
    if (argc == 2 && std::string(argv[1]) == "debug") {   // these alone: NAOMI_TEST_GDB tries another gdb
        test_debug();
        std::cout << g_pass << " pass / " << g_fail << " fail\n";
        return g_fail == 0 ? 0 : 1;
    }
    std::cout << "naomi_selftest\n\n-- text codec --\n";
    test_text_codec();
    std::cout << "\n-- text file --\n";
    test_text_file();
    std::cout << "\n-- unsaved, and the disk --\n";
    test_unsaved();
    std::cout << "\n-- app --\n";
    test_app();
    std::cout << "\n-- about --\n";
    test_about();
    std::cout << "\n-- palette --\n";
    test_palette();
    std::cout << "\n-- settings --\n";
    test_settings();
    std::cout << "\n-- project file --\n";
    test_project_file();
    std::cout << "\n-- files --\n";
    test_files();
    std::cout << "\n-- folder --\n";
    test_folder();
    std::cout << "\n-- search --\n";
    test_search();
    std::cout << "\n-- replace --\n";
    test_replace();
    std::cout << "\n-- format --\n";
    test_format();
    std::cout << "\n-- build --\n";
    test_build();
    std::cout << "\n-- terminal --\n";
    test_terminal();
    std::cout << "\n-- git --\n";
    test_git();
    std::cout << "\n-- compare --\n";
    test_compare();
    std::cout << "\n-- help --\n";
    test_help();
    test_names();
    test_offers();
    test_languages();
    std::cout << "\n-- debug --\n";
    test_debug();
    std::cout << "\n-- info --\n";
    test_info();
    std::cout << "\n-- edit --\n";
    test_edit();
    std::cout << "\n-- preview --\n";
    test_preview();
    std::cout << "\n-- undo --\n";
    test_undo();
    std::cout << "-----------------------------------------------\n"
              << g_pass << " pass / " << g_fail << " fail";
    if (g_skip) std::cout << " / " << g_skip << " skipped";
    std::cout << "\n";
    return g_fail == 0 ? 0 : 1;
}
