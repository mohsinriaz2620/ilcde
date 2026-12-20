/*
 * File: src/main.cpp
 * Purpose:
 *   Entry point for the ILCDE command-line executable.
 *   Delegates argument parsing and command execution to CLIApp::run
 *   (SRS FR-12, FR-13, FR-14, NFR-03, UC-01..UC-04).
 */

#include <iostream>

#include "cli/cli_app.hpp"

using namespace std;
using namespace ilcde;

/*
 * Function: main
 *   Starts the ILCDE CLI application and forwards its exit status.
 */
int main(int argc, char* argv[]) {
    return CLIApp::run(argc, argv);
}
