/*
 * File: src/input_handler.cpp
 * Purpose:
 *   Implements InputHandler for binary-exact reading, line-ending-aware
 *   parsing, Queue loading, and lossless writing of log files
 *   (SRS FR-01, FR-02, FR-14, NFR-02).
 *
 * Key Idea:
 *   Binary streams preserve every byte including \r, \n, tabs, non-ASCII
 *   characters, and even embedded '\0' bytes. A single linear scan splits
 *   lines while keeping a 2-bit LineEnding tag per entry, guaranteeing
 *   exact round-trip reconstruction in O(N) time.
 *
 * Complexity Summary:
 *   - Time:  O(N) where N is the total input size in bytes
 *   - Space: O(N) to hold raw bytes and parsed entries
 */

#include "core/input_handler.hpp"

#include <cctype>
#include <fstream>
#include <iostream>
#include <string>

using namespace std;
using namespace ilcde;

/*
 * Helper: to_lower_ascii
 *   Converts an ASCII character to lowercase safely via unsigned char so
 *   extension checks accept .LOG, .Log, .txt, and .TXT equally.
 */
static char to_lower_ascii(char ch) {
    unsigned char uch = (unsigned char)ch;
    return (char)tolower(uch);
}

/*
 * Method: InputHandler::has_supported_extension
 *   Checks whether the last 4 characters of file_path match ".log" or
 *   ".txt" case-insensitively. Rejects directories or shorter names.
 */
bool InputHandler::has_supported_extension(const string& file_path) {
    if (file_path.size() < 4) {
        return false;
    }

    const size_t start = file_path.size() - 4;
    string suffix = "";
    for (size_t i = start; i < file_path.size(); ++i) {
        suffix += to_lower_ascii(file_path[i]);
    }

    return (suffix == ".log" || suffix == ".txt");
}

/*
 * Method: InputHandler::read_raw_bytes
 *   Opens the file in binary mode, jumps to the end to determine exact
 *   byte count, reserves the output string once, and reads all bytes.
 *   A 0-byte empty file succeeds with out_bytes set to "".
 */
bool InputHandler::read_raw_bytes(const string& file_path,
                                  string& out_bytes,
                                  string& out_error) {
    out_bytes.clear();
    out_error.clear();

    ifstream in(file_path.c_str(), ios::in | ios::binary);
    if (!in.is_open()) {
        out_error = "Cannot open input file: " + file_path;
        return false;
    }

    /* Seek to EOF to compute exact file size without extra allocations. */
    in.seekg(0, ios::end);
    streampos end_pos = in.tellg();
    if (end_pos < 0) {
        out_error = "Failed to determine size of input file: " + file_path;
        return false;
    }

    const size_t file_size = (size_t)end_pos;
    in.seekg(0, ios::beg);

    if (file_size == 0) {
        return true;
    }

    out_bytes.resize(file_size);
    in.read(&out_bytes[0], (streamsize)file_size);
    if (!in) {
        out_bytes.clear();
        out_error = "Failed while reading bytes from file: " + file_path;
        return false;
    }

    return true;
}

/*
 * Method: InputHandler::parse_bytes_to_entries
 *   Performs a single left-to-right pass over raw_bytes:
 *     - "\r\n" emits a line tagged LE_CRLF and skips 2 bytes.
 *     - "\r"   emits a line tagged LE_CR   and skips 1 byte.
 *     - "\n"   emits a line tagged LE_LF   and skips 1 byte.
 *     - Any trailing text after the last terminator emits LE_NONE.
 */
void InputHandler::parse_bytes_to_entries(const string& raw_bytes,
                                          DynamicArray<RawLogEntry>& out_entries) {
    out_entries.clear();
    if (raw_bytes.empty()) {
        return;
    }

    /* Pre-reserve using exact line count to avoid repeated heap reallocations. */
    out_entries.reserve(count_lines(raw_bytes));

    size_t line_start = 0;
    size_t i = 0;
    const size_t n = raw_bytes.size();

    while (i < n) {
        const char ch = raw_bytes[i];
        if (ch == '\r') {
            string line = raw_bytes.substr(line_start, i - line_start);
            if (i + 1 < n && raw_bytes[i + 1] == '\n') {
                out_entries.push_back(RawLogEntry(line, LE_CRLF));
                i += 2;
            } else {
                out_entries.push_back(RawLogEntry(line, LE_CR));
                i += 1;
            }
            line_start = i;
        } else if (ch == '\n') {
            string line = raw_bytes.substr(line_start, i - line_start);
            out_entries.push_back(RawLogEntry(line, LE_LF));
            i += 1;
            line_start = i;
        } else {
            ++i;
        }
    }

    /* Preserve final line if the file does not end with a newline. */
    if (line_start < n) {
        string tail = raw_bytes.substr(line_start, n - line_start);
        out_entries.push_back(RawLogEntry(tail, LE_NONE));
    }
}

/*
 * Method: InputHandler::count_lines
 *   Counts logical log entries in O(N) time and O(1) extra space, matching
 *   the exact CRLF / CR / LF / trailing-line rules of parse_bytes_to_entries.
 */
size_t InputHandler::count_lines(const string& raw_bytes) {
    if (raw_bytes.empty()) {
        return 0;
    }

    size_t count = 0;
    size_t line_start = 0;
    size_t i = 0;
    const size_t n = raw_bytes.size();

    while (i < n) {
        const char ch = raw_bytes[i];
        if (ch == '\r') {
            count += 1;
            if (i + 1 < n && raw_bytes[i + 1] == '\n') {
                i += 2;
            } else {
                i += 1;
            }
            line_start = i;
        } else if (ch == '\n') {
            count += 1;
            i += 1;
            line_start = i;
        } else {
            ++i;
        }
    }

    if (line_start < n) {
        count += 1;
    }
    return count;
}

/*
 * Method: InputHandler::read_log_file
 *   High-level helper that checks file extension (when requested), reads
 *   raw bytes from disk, records original size, and parses log entries.
 */
bool InputHandler::read_log_file(const string& file_path,
                                 DynamicArray<RawLogEntry>& out_entries,
                                 size_t& out_original_size,
                                 string& out_error,
                                 bool check_extension) {
    out_entries.clear();
    out_original_size = 0;
    out_error.clear();

    if (check_extension && !has_supported_extension(file_path)) {
        out_error = "Unsupported file format (expected .log or .txt): " + file_path;
        return false;
    }

    string raw_bytes;
    if (!read_raw_bytes(file_path, raw_bytes, out_error)) {
        return false;
    }

    out_original_size = raw_bytes.size();
    parse_bytes_to_entries(raw_bytes, out_entries);
    return true;
}

/*
 * Method: InputHandler::read_multiple_log_files
 *   Processes a list of input paths in order, validating each file and
 *   appending all parsed entries sequentially into out_entries.
 *   Clears partial output and returns false if any file fails.
 */
bool InputHandler::read_multiple_log_files(const DynamicArray<string>& file_paths,
                                           DynamicArray<RawLogEntry>& out_entries,
                                           size_t& out_total_size,
                                           string& out_error) {
    out_entries.clear();
    out_total_size = 0;
    out_error.clear();

    if (file_paths.empty()) {
        out_error = "No input log files were provided.";
        return false;
    }

    for (size_t i = 0; i < file_paths.size(); ++i) {
        DynamicArray<RawLogEntry> file_entries;
        size_t file_size = 0;
        if (!read_log_file(file_paths[i], file_entries, file_size, out_error, true)) {
            out_entries.clear();
            out_total_size = 0;
            return false;
        }
        for (size_t j = 0; j < file_entries.size(); ++j) {
            out_entries.push_back(file_entries[j]);
        }
        out_total_size += file_size;
    }

    return true;
}

/*
 * Method: InputHandler::enqueue_entries
 *   Clears out_queue and enqueues each entry in original order so the
 *   Preprocessor can consume entries sequentially (FIFO).
 */
void InputHandler::enqueue_entries(const DynamicArray<RawLogEntry>& entries,
                                   Queue<RawLogEntry>& out_queue) {
    out_queue.clear();
    for (size_t i = 0; i < entries.size(); ++i) {
        out_queue.enqueue(entries[i]);
    }
}

/*
 * Method: InputHandler::entries_to_bytes
 *   Calculates the exact final byte length up front to perform a single
 *   reserve(), then writes every entry's content plus its original ending.
 */
string InputHandler::entries_to_bytes(const DynamicArray<RawLogEntry>& entries) {
    size_t total_size = 0;
    for (size_t i = 0; i < entries.size(); ++i) {
        total_size += entries[i].content.size();
        total_size += line_ending_bytes(entries[i].ending).size();
    }

    string result;
    result.reserve(total_size);
    for (size_t i = 0; i < entries.size(); ++i) {
        result.append(entries[i].content);
        result.append(line_ending_bytes(entries[i].ending));
    }

    return result;
}

/*
 * Method: InputHandler::write_raw_bytes
 *   Opens file_path in binary truncate mode and writes raw_bytes verbatim.
 *   Detects inaccessible output directories and partial/failed writes.
 */
bool InputHandler::write_raw_bytes(const string& file_path,
                                   const string& raw_bytes,
                                   string& out_error) {
    out_error.clear();

    ofstream out(file_path.c_str(), ios::out | ios::binary | ios::trunc);
    if (!out.is_open()) {
        out_error = "Cannot open output file for writing: " + file_path;
        return false;
    }

    if (!raw_bytes.empty()) {
        out.write(raw_bytes.data(), (streamsize)raw_bytes.size());
    }
    out.flush();

    if (!out) {
        out_error = "Failed while writing bytes to output file: " + file_path;
        return false;
    }

    return true;
}

/*
 * Method: InputHandler::write_log_file
 *   Reconstructs raw bytes from parsed entries and saves them to disk.
 */
bool InputHandler::write_log_file(const string& file_path,
                                  const DynamicArray<RawLogEntry>& entries,
                                  string& out_error) {
    string raw_bytes = entries_to_bytes(entries);
    return write_raw_bytes(file_path, raw_bytes, out_error);
}
