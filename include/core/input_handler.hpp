/*
 * File: include/core/input_handler.hpp
 * Purpose:
 *   Declares the InputHandler module responsible for validating, reading,
 *   splitting, queueing, reconstructing, and writing plain-text log files
 *   in strict binary mode (SRS FR-01, FR-02, FR-14, NFR-02).
 *
 * Key Idea:
 *   Standard text-mode getline() strips line endings and loses whether a
 *   file used \r\n, \n, \r, or lacked a trailing newline. InputHandler
 *   reads raw binary bytes and attaches a LineEnding tag to every entry
 *   so reconstruction is always byte-for-byte identical.
 *
 * Complexity Summary:
 *   - Reading / parsing:       O(N) time, O(N) space (N = file size in bytes)
 *   - Reconstructing / saving: O(N) time, O(N) space
 */

#ifndef ILCDE_CORE_INPUT_HANDLER_HPP
#define ILCDE_CORE_INPUT_HANDLER_HPP

#include <cstddef>
#include <iostream>
#include <string>

#include "core/types.hpp"
#include "ds/dynamic_array.hpp"
#include "ds/queue.hpp"

namespace ilcde {

using namespace std;

/*
 * Class: InputHandler
 *   Concrete utility class (no templates) grouping file validation,
 *   binary reading, line parsing, Queue pipeline loading, and binary
 *   reconstruction/writing operations.
 */
class InputHandler {
public:
    /*
     * Method: has_supported_extension
     *   Returns true if file_path ends with .log or .txt (case-insensitive).
     *   Used to enforce SRS Section 2.4 supported input formats.
     */
    static bool has_supported_extension(const string& file_path);

    /*
     * Method: read_raw_bytes
     *   Opens file_path in binary mode and loads every byte verbatim into
     *   out_bytes. Handles 0-byte empty files cleanly. On failure, writes
     *   a clear diagnostic message into out_error and returns false.
     */
    static bool read_raw_bytes(const string& file_path,
                               string& out_bytes,
                               string& out_error);

    /*
     * Method: parse_bytes_to_entries
     *   Splits raw_bytes into RawLogEntry records while preserving exact
     *   line order and tagging each line's exact ending (CRLF, CR, LF, or
     *   NONE if the final line lacks a trailing newline).
     */
    static void parse_bytes_to_entries(const string& raw_bytes,
                                       DynamicArray<RawLogEntry>& out_entries);

    /*
     * Method: count_lines
     *   Counts the exact number of logical log entries inside raw_bytes
     *   matching parse_bytes_to_entries without allocating RawLogEntry copies.
     */
    static size_t count_lines(const string& raw_bytes);

    /*
     * Method: read_log_file
     *   Validates (optionally) that file_path has a supported extension,
     *   reads raw bytes, stores byte length in out_original_size, and
     *   populates out_entries.
     */
    static bool read_log_file(const string& file_path,
                              DynamicArray<RawLogEntry>& out_entries,
                              size_t& out_original_size,
                              string& out_error,
                              bool check_extension = true);

    /*
     * Method: read_multiple_log_files
     *   Reads one or more supported log files sequentially and appends all
     *   entries into out_entries in file and line order (SRS FR-01, FR-02).
     */
    static bool read_multiple_log_files(const DynamicArray<string>& file_paths,
                                        DynamicArray<RawLogEntry>& out_entries,
                                        size_t& out_total_size,
                                        string& out_error);

    /*
     * Method: enqueue_entries
     *   Loads all RawLogEntry items into a FIFO Queue in exact sequence
     *   for downstream sequential preprocessing (SRS Section 6.1.E).
     */
    static void enqueue_entries(const DynamicArray<RawLogEntry>& entries,
                                Queue<RawLogEntry>& out_queue);

    /*
     * Method: entries_to_bytes
     *   Reconstructs the exact raw byte stream by concatenating every
     *   entry's content and its recorded original LineEnding bytes.
     */
    static string entries_to_bytes(const DynamicArray<RawLogEntry>& entries);

    /*
     * Method: write_raw_bytes
     *   Writes raw_bytes verbatim to file_path in binary mode. Reports
     *   inaccessible directories or write errors in out_error (SRS FR-14).
     */
    static bool write_raw_bytes(const string& file_path,
                                const string& raw_bytes,
                                string& out_error);

    /*
     * Method: write_log_file
     *   Converts entries back to raw bytes and writes them to file_path.
     */
    static bool write_log_file(const string& file_path,
                               const DynamicArray<RawLogEntry>& entries,
                               string& out_error);
};

}  // namespace ilcde

#endif  // ILCDE_CORE_INPUT_HANDLER_HPP
