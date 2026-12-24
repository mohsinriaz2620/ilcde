/*
 * File: include/core/version.hpp
 * Purpose:
 *   Single source of truth for ILCDE semantic version constants used by the
 *   core library API, CLI application, and CMake package configuration.
 *
 * Key Idea:
 *   Centralizing version numbers in one lightweight header avoids drift
 *   between CLI banners, library headers, and packaged releases.
 *
 * Complexity Summary:
 *   - Compile-time constants only (O(1) runtime cost).
 */

#ifndef ILCDE_CORE_VERSION_HPP
#define ILCDE_CORE_VERSION_HPP

#include <iostream>
#include <string>

#define ILCDE_VERSION_MAJOR 2
#define ILCDE_VERSION_MINOR 0
#define ILCDE_VERSION_PATCH 0
#define ILCDE_VERSION_STRING "2.0.0"

namespace ilcde {

using namespace std;

/*
 * Function: get_version_string
 *   Returns the library semantic version string ("MAJOR.MINOR.PATCH").
 */
inline string get_version_string() {
    return ILCDE_VERSION_STRING;
}

}  // namespace ilcde

#endif  // ILCDE_CORE_VERSION_HPP
