#include <iostream>
#include <string_view>

int main(int argc, char* argv[]) {
    if (argc >= 2) {
        const std::string_view arg(argv[1]);
        if (arg == "--version" || arg == "-v") {
            std::cout << "ILCDE v0.1.0 - Phase 1 Foundation Build\n";
            return 0;
        }
        if (arg == "--help" || arg == "-h") {
            std::cout << "ILCDE v0.1.0 - Intelligent Log Compression and Deduplication Engine\n"
                      << "Phase 1 Foundation Build (custom DSA layer ready).\n"
                      << "Usage: ilcde [--version | --help]\n"
                      << "Full CLI commands (compress, decompress, compare, stats) arrive in Phase 4.\n";
            return 0;
        }
    }

    std::cout << "ILCDE v0.1.0 - Phase 1 Foundation Build\n"
              << "Run with --help for details.\n";
    return 0;
}
