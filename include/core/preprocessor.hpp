/*
 * File: include/core/preprocessor.hpp
 * Purpose:
 *   Declares the Preprocessor module responsible for tokenizing log lines,
 *   recognizing common variable fields ({TIME}, {UUID}, {IP}, {HEX}, {ID}),
 *   replacing them with escape-safe sentinel placeholders, and reconstructing
 *   the original lines losslessly (SRS FR-03, FR-04, TC-02, TC-03, TC-09).
 *
 * Key Idea:
 *   Uses fast deterministic character scanners instead of std::regex to
 *   avoid backtracking overhead. Each detected variable slot is encoded
 *   internally as SENTINEL_CHAR (0x1F) followed by a 1-byte ParamType code,
 *   while any literal 0x1F byte in the raw log is escaped as 0x1F 0x00.
 *   This guarantees that literal text like "{IP}" or "{TIME}" in log files
 *   never collides with placeholder markers during reconstruction.
 *
 * Complexity Summary:
 *   - normalize_entry:   O(L) time, O(L) space (L = line length in bytes)
 *   - reconstruct_line:  O(L) time, O(L) space
 */

#ifndef ILCDE_CORE_PREPROCESSOR_HPP
#define ILCDE_CORE_PREPROCESSOR_HPP

#include <cstddef>
#include <iostream>
#include <string>

#include "core/types.hpp"
#include "ds/dynamic_array.hpp"

namespace ilcde {

using namespace std;

/*
 * Class: Preprocessor
 *   Concrete utility class (no templates) that separates static log message
 *   structures from changing variable parameters and reverses the process
 *   byte-for-byte during decompression.
 */
class Preprocessor {
public:
    /*
     * Method: normalize_entry
     *   Scans raw_entry.content from left to right, extracts variable values
     *   into out_entry.params in order, and builds the canonical template
     *   using SENTINEL_CHAR markers in out_entry.normalized_template.
     *   Copies raw_entry.ending verbatim.
     */
    static void normalize_entry(const RawLogEntry& raw_entry,
                                NormalizedEntry& out_entry);

    /*
     * Method: normalize_all
     *   Normalizes every RawLogEntry in raw_entries sequentially and stores
     *   the corresponding NormalizedEntry results in out_entries.
     */
    static void normalize_all(const DynamicArray<RawLogEntry>& raw_entries,
                              DynamicArray<NormalizedEntry>& out_entries);

    /*
     * Method: count_template_slots
     *   Counts how many variable parameter slots (PARAM_TIME..PARAM_ID) exist
     *   inside normalized_template. Escaped literal bytes (PARAM_ESC_LITERAL)
     *   are NOT counted because they consume no parameter value.
     */
    static size_t count_template_slots(const string& normalized_template);

    /*
     * Method: reconstruct_line
     *   Expands normalized_template using consecutive values from param_pool
     *   starting at inout_param_cursor, advancing the cursor for each filled
     *   slot. Returns false with a clear message in out_error if a sentinel
     *   marker is malformed or param_pool runs out of values.
     */
    static bool reconstruct_line(const string& normalized_template,
                                 const DynamicArray<string>& param_pool,
                                 size_t& inout_param_cursor,
                                 string& out_content,
                                 string& out_error);

    /*
     * Method: reconstruct_entry
     *   Convenience wrapper that reconstructs a single NormalizedEntry back
     *   into its exact original RawLogEntry (content and LineEnding).
     */
    static bool reconstruct_entry(const NormalizedEntry& norm_entry,
                                  RawLogEntry& out_raw_entry,
                                  string& out_error);

    /*
     * Method: format_template_for_display
     *   Converts internal sentinel markers (0x1F + ParamType) into readable
     *   placeholders such as {TIME}, {UUID}, {IP}, {HEX}, and {ID} for CLI
     *   reports and demonstration output (SRS Section 1.2, FR-12).
     */
    static string format_template_for_display(const string& normalized_template);

    /*
     * Method: param_type_placeholder
     *   Returns the human-readable placeholder label for a ParamType code.
     */
    static string param_type_placeholder(ParamType type);
};

}  // namespace ilcde

#endif  // ILCDE_CORE_PREPROCESSOR_HPP
