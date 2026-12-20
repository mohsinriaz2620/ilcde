/*
 * File: include/core/types.hpp
 * Purpose:
 *   Shared concrete data structures and enums used across the ILCDE
 *   preprocessing, pattern detection, deduplication, and serialization
 *   stages (SRS FR-01 through FR-08, NFR-02).
 *
 * Key Idea:
 *   Every log line is stored with its exact original LineEnding tag
 *   (NONE, LF, CRLF, or CR) so Windows, Unix, mixed, or trailing-newline-free
 *   files can be reconstructed byte-for-byte. Variable placeholders inside
 *   internal normalized templates use the ASCII Unit Separator byte (0x1F)
 *   followed by a ParamType code so literal text like "{IP}" never collides.
 *
 * Complexity Summary:
 *   - Struct storage: O(total bytes of log content and parameters)
 *   - Helpers:        O(1) per line-ending lookup
 */

#ifndef ILCDE_CORE_TYPES_HPP
#define ILCDE_CORE_TYPES_HPP

#include <cstddef>
#include <iostream>
#include <string>

#include "ds/dynamic_array.hpp"

namespace ilcde {

using namespace std;

/*
 * Enum: LineEnding
 *   Records the exact line terminator that originally followed a log entry.
 *   Preserving this 2-bit tag guarantees exact byte-level reconstruction
 *   across Windows (\r\n), Linux (\n), old Mac (\r), and EOF lines.
 */
enum LineEnding {
    LE_NONE = 0,
    LE_LF = 1,
    LE_CRLF = 2,
    LE_CR = 3
};

/*
 * Function: line_ending_to_string
 *   Returns a readable label ("NONE", "LF", "CRLF", "CR") for console
 *   output, debugging, and test diagnostics.
 */
inline string line_ending_to_string(LineEnding ending) {
    if (ending == LE_LF) {
        return "LF";
    }
    if (ending == LE_CRLF) {
        return "CRLF";
    }
    if (ending == LE_CR) {
        return "CR";
    }
    return "NONE";
}

/*
 * Function: line_ending_bytes
 *   Returns the exact raw byte sequence corresponding to a LineEnding tag
 *   so reconstructed files match the original byte-for-byte.
 */
inline string line_ending_bytes(LineEnding ending) {
    if (ending == LE_LF) {
        return "\n";
    }
    if (ending == LE_CRLF) {
        return "\r\n";
    }
    if (ending == LE_CR) {
        return "\r";
    }
    return "";
}

/*
 * Enum: ParamType
 *   Identifies recognized variable field categories replaced during log
 *   normalization (SRS FR-03). PARAM_ESC_LITERAL escapes a literal 0x1F
 *   byte present in the original log line.
 */
enum ParamType {
    PARAM_ESC_LITERAL = 0,
    PARAM_TIME = 1,
    PARAM_UUID = 2,
    PARAM_IP = 3,
    PARAM_HEX = 4,
    PARAM_ID = 5
};

/*
 * Constant: SENTINEL_CHAR
 *   ASCII Unit Separator (0x1F) used internally to mark variable slots in
 *   normalized templates without colliding with literal braces like "{IP}".
 */
const char SENTINEL_CHAR = '\x1F';

/*
 * Struct: RawLogEntry
 *   Represents a single log line read directly from an input file before
 *   preprocessing, preserving its exact content bytes and line ending.
 */
struct RawLogEntry {
    string content;
    LineEnding ending;

    /* Default constructor: creates an empty line with no ending. */
    RawLogEntry() : content(""), ending(LE_NONE) {}

    /* Parameterized constructor storing line content and terminator tag. */
    RawLogEntry(const string& text, LineEnding end_type)
        : content(text), ending(end_type) {}

    /* Prints the entry content and its line-ending tag via cout. */
    void print(size_t index = 0) const {
        cout << "[" << index << "] (" << line_ending_to_string(ending)
             << ") " << content << "\n";
    }
};

/*
 * Struct: NormalizedEntry
 *   Output of the Preprocessor for one log line: a generalized template
 *   string (with SENTINEL_CHAR markers) plus the extracted original values
 *   in left-to-right order so the line can be restored exactly.
 */
struct NormalizedEntry {
    string normalized_template;
    DynamicArray<string> params;
    LineEnding ending;

    /* Default constructor: starts with empty template and no parameters. */
    NormalizedEntry() : normalized_template(""), params(), ending(LE_NONE) {}
};

/*
 * Struct: DedupRecord
 *   One entry in the deduplicated stream preserving original file order.
 *   If is_exact_dup is true, ref_id points to the first identical entry's
 *   index. Otherwise, ref_id is the TemplateID in the template dictionary.
 */
struct DedupRecord {
    bool is_exact_dup;
    int ref_id;
    LineEnding ending;

    /* Default constructor: initializes a template reference record. */
    DedupRecord() : is_exact_dup(false), ref_id(0), ending(LE_NONE) {}

    /* Parameterized constructor for either exact-duplicate or template entry. */
    DedupRecord(bool exact, int id, LineEnding end_type)
        : is_exact_dup(exact), ref_id(id), ending(end_type) {}
};

/*
 * Struct: DeduplicatedStream
 *   Compact intermediate representation produced by PatternDeduplicator
 *   (SRS FR-06, FR-07, FR-08). Stores unique templates once, records in
 *   original line order, and all extracted parameters grouped together.
 */
struct DeduplicatedStream {
    DynamicArray<string> templates;
    DynamicArray<int> template_counts;
    DynamicArray<DedupRecord> records;
    DynamicArray<string> param_pool;
    size_t total_entries;
    size_t exact_dup_count;
    size_t template_repeat_count;

    /* Default constructor: initializes all counters to zero. */
    DeduplicatedStream()
        : templates(),
          template_counts(),
          records(),
          param_pool(),
          total_entries(0),
          exact_dup_count(0),
          template_repeat_count(0) {}

    /* Empties all dynamic arrays and resets statistics counters. */
    void clear() {
        templates.clear();
        template_counts.clear();
        records.clear();
        param_pool.clear();
        total_entries = 0;
        exact_dup_count = 0;
        template_repeat_count = 0;
    }

    /* Prints a readable deduplication summary via cout. */
    void print_summary() const {
        cout << "DeduplicatedStream {\n"
             << "  total_entries:          " << total_entries << "\n"
             << "  unique_templates:       " << templates.size() << "\n"
             << "  exact_duplicates:       " << exact_dup_count << "\n"
             << "  template_repeats:       " << template_repeat_count << "\n"
             << "  stored_parameters:      " << param_pool.size() << "\n"
             << "}\n";
    }
};

}  // namespace ilcde

#endif  // ILCDE_CORE_TYPES_HPP
