/*
 * File: include/cli/console_menu.hpp
 * Purpose:
 *   Declares the interactive menu-driven console interface (ConsoleMenu)
 *   for ILCDE with strict line-oriented input validation, a live DSA
 *   Operations Explorer (Insert, Search, Update, Delete, Traverse, Queue
 *   loading, Stack history, and MergeSort ranking), and a built-in Data
 *   Structure Justification & Time Complexity reference view
 *   (SRS FR-12..14, NFR-03, UC-01..04 + Course Project Expectations #2-#5).
 *
 * Key Idea:
 *   Every user prompt reads a complete line via std::getline and validates
 *   it manually before converting to integers or paths. Invalid inputs never
 *   leave the stream in a bad state or trigger infinite loops, and EOF exits
 *   cleanly for automated/piped testing.
 *
 * Complexity Summary:
 *   - Menu dispatch & validation: O(L) per input line
 *   - DSA Explorer operations:    HashTable O(1) avg CRUD, Queue/Stack O(1),
 *                                 MergeSort ranking O(T log T)
 */

#ifndef ILCDE_CLI_CONSOLE_MENU_HPP
#define ILCDE_CLI_CONSOLE_MENU_HPP

#include <iostream>
#include <string>

namespace ilcde {

using namespace std;

/*
 * Class: ConsoleMenu
 *   Concrete interactive console UI (no templates) exposing all ILCDE
 *   compression/benchmark commands plus a live Template Dictionary explorer.
 */
class ConsoleMenu {
public:
    /*
     * Method: run_interactive
     *   Starts the main menu loop reading from 'in' and writing to 'out'.
     *   Defaults to cin/cout for normal interactive runs while allowing
     *   stream injection during automated testing. Returns 0 on clean exit.
     */
    static int run_interactive(istream& in = cin, ostream& out = cout);

    /*
     * Method: print_ds_justifications_and_complexity
     *   Prints a clear table explaining why each custom data structure and
     *   core algorithm was chosen along with its time and space complexity.
     */
    static void print_ds_justifications_and_complexity(ostream& out = cout);
};

}  // namespace ilcde

#endif  // ILCDE_CLI_CONSOLE_MENU_HPP
