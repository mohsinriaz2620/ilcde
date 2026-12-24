/*
 * File: include/cli/cli_app.hpp
 * Purpose:
 *   Declares the CLIApp command-line interface handling direct commands for
 *   compression, decompression, header inspection, comparative benchmarking,
 *   and byte-exact verification (SRS FR-12, FR-13, FR-14, NFR-03, UC-01..04).
 *
 * Supported Commands:
 *   ilcde                  (launches interactive menu-driven console UI)
 *   ilcde menu             (launches interactive menu-driven console UI)
 *   ilcde compress <input.log> <output.ilcde> [--baseline] [--top N]
 *   ilcde decompress <input.ilcde> <output.log>
 *   ilcde stats <input.ilcde>
 *   ilcde compare <input.log>
 *   ilcde verify <file_a> <file_b>
 *   ilcde analyze <input.log> [options]
 *   ilcde --version | -v
 *   ilcde --help | -h
 *
 * Complexity Summary:
 *   - Argument parsing: O(argc)
 */

#ifndef ILCDE_CLI_CLI_APP_HPP
#define ILCDE_CLI_CLI_APP_HPP

#include <iostream>
#include <string>

namespace ilcde {

using namespace std;

/*
 * Class: CLIApp
 *   Concrete CLI dispatcher (no templates) with strict argument validation
 *   and clear user-facing error diagnostics (exit 0 on success, 1 on error).
 */
class CLIApp {
public:
    /*
     * Method: run
     *   Parses argc/argv and dispatches to the requested subcommand handler.
     */
    static int run(int argc, char* argv[]);

    /* Prints the ILCDE version banner via cout. */
    static void print_version();

    /* Prints formatted CLI usage instructions via cout. */
    static void print_usage();
};

}  // namespace ilcde

#endif  // ILCDE_CLI_CLI_APP_HPP
