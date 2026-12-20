/*
 * File: tests/test_phase2.cpp
 * Purpose:
 *   Unit test suite for Phase 2 core pipeline modules.
 *   Currently tests Phase 2.1 (core types and binary-exact InputHandler):
 *     - Supported extension validation (.log/.txt) and FR-14 error handling
 *     - 0-byte empty file handling (SRS TC-07)
 *     - Byte-exact preservation of LF, CRLF, CR, NONE, blank lines, and
 *       unusual characters including literal "{IP}" and embedded '\0' (TC-09)
 *     - Multi-file sequential reading and FIFO Queue buffering (FR-01, FR-02)
 *
 * Note:
 *   Written with ZERO templates (uses concrete TestFunc function pointers)
 *   per the global coding style rules in AGENTS.md.
 */

#include <chrono>
#include <cstdio>
#include <iostream>
#include <string>

#include "core/input_handler.hpp"
#include "core/types.hpp"
#include "ds/dynamic_array.hpp"
#include "ds/queue.hpp"

using namespace std;
using namespace ilcde;

namespace {

int g_total_assertions = 0;
int g_failed_assertions = 0;

/*
 * Function: check
 *   Tracks a single assertion outcome and logs failure details to cerr.
 */
void check(bool condition, const char* expr, int line) {
    ++g_total_assertions;
    if (!condition) {
        ++g_failed_assertions;
        cerr << "  [FAIL] line " << line << ": " << expr << '\n';
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

/* Plain function pointer type for test suites (no templates). */
using TestFunc = void (*)();

/*
 * Function: run_suite
 *   Executes one named test suite, measures runtime in ms, and prints pass/fail.
 */
bool run_suite(const char* name, TestFunc fn) {
    const int before_asserts = g_total_assertions;
    const int before_fails = g_failed_assertions;
    const auto start = chrono::steady_clock::now();

    fn();

    const auto end = chrono::steady_clock::now();
    const double ms = chrono::duration<double, milli>(end - start).count();
    const int ran = g_total_assertions - before_asserts;
    const int fails = g_failed_assertions - before_fails;

    cout << (fails == 0 ? "[PASS] " : "[FAIL] ") << name
         << " (" << (ran - fails) << "/" << ran << " assertions, "
         << ms << " ms)\n";
    return fails == 0;
}

/*
 * Test Suite: test_extension_and_error_handling
 *   Checks extension validation (.log/.txt case-insensitive), missing input
 *   file reporting, and inaccessible output directory reporting (FR-01, FR-14).
 */
void test_extension_and_error_handling() {
    CHECK(InputHandler::has_supported_extension("server.log"));
    CHECK(InputHandler::has_supported_extension("events.txt"));
    CHECK(InputHandler::has_supported_extension("APP.LOG"));
    CHECK(InputHandler::has_supported_extension("NOTES.TXT"));
    CHECK(InputHandler::has_supported_extension("datasets/sample.Log"));

    CHECK(!InputHandler::has_supported_extension("data.csv"));
    CHECK(!InputHandler::has_supported_extension("archive.bin"));
    CHECK(!InputHandler::has_supported_extension("noext"));
    CHECK(!InputHandler::has_supported_extension(".x"));

    DynamicArray<RawLogEntry> entries;
    size_t original_size = 999;
    string err;

    /* Unsupported extension must be rejected cleanly. */
    CHECK(!InputHandler::read_log_file("bin/fake.csv", entries, original_size, err));
    CHECK(!err.empty());
    CHECK(entries.empty());
    CHECK(original_size == 0);

    /* Missing file must return false with a clear error message. */
    CHECK(!InputHandler::read_log_file("bin/does_not_exist_999.log", entries, original_size, err));
    CHECK(!err.empty());

    /* Inaccessible output directory must return false with error message. */
    CHECK(!InputHandler::write_raw_bytes("bin/no_such_dir_999/out.log", "abc", err));
    CHECK(!err.empty());

    /* Empty file list passed to read_multiple_log_files must fail cleanly. */
    DynamicArray<string> empty_list;
    CHECK(!InputHandler::read_multiple_log_files(empty_list, entries, original_size, err));
    CHECK(!err.empty());
}

/*
 * Test Suite: test_empty_file
 *   Verifies that a 0-byte log file reads cleanly with 0 entries and writes
 *   back an exact 0-byte file (SRS TC-07).
 */
void test_empty_file() {
    const string path_in = "bin/tmp_p2_empty_in.log";
    const string path_out = "bin/tmp_p2_empty_out.log";
    string err;

    CHECK(InputHandler::write_raw_bytes(path_in, "", err));

    DynamicArray<RawLogEntry> entries;
    size_t orig_size = 123;
    CHECK(InputHandler::read_log_file(path_in, entries, orig_size, err));
    CHECK(orig_size == 0);
    CHECK(entries.empty());

    string reconstructed = InputHandler::entries_to_bytes(entries);
    CHECK(reconstructed.empty());

    CHECK(InputHandler::write_log_file(path_out, entries, err));
    string disk_bytes;
    CHECK(InputHandler::read_raw_bytes(path_out, disk_bytes, err));
    CHECK(disk_bytes.empty());

    remove(path_in.c_str());
    remove(path_out.c_str());
}

/*
 * Test Suite: test_line_endings_and_byte_identity
 *   Tests Unix LF, Windows CRLF, old Mac CR, missing trailing newline (NONE),
 *   consecutive blank lines, mixed endings, and unusual characters including
 *   tabs, literal "{IP}", non-ASCII bytes, and an embedded '\0' byte (TC-09).
 */
void test_line_endings_and_byte_identity() {
    DynamicArray<RawLogEntry> entries;

    /* 1. Pure Unix LF */
    const string lf_data = "line1\nline2\n\nline4\n";
    InputHandler::parse_bytes_to_entries(lf_data, entries);
    CHECK(entries.size() == 4);
    CHECK(entries[0].content == "line1" && entries[0].ending == LE_LF);
    CHECK(entries[2].content == "" && entries[2].ending == LE_LF);
    CHECK(InputHandler::entries_to_bytes(entries) == lf_data);

    /* 2. Pure Windows CRLF including blank line */
    const string crlf_data = "alpha\r\n\r\nbeta\r\n";
    InputHandler::parse_bytes_to_entries(crlf_data, entries);
    CHECK(entries.size() == 3);
    CHECK(entries[0].content == "alpha" && entries[0].ending == LE_CRLF);
    CHECK(entries[1].content == "" && entries[1].ending == LE_CRLF);
    CHECK(entries[2].content == "beta" && entries[2].ending == LE_CRLF);
    CHECK(InputHandler::entries_to_bytes(entries) == crlf_data);

    /* 3. Pure old Mac CR */
    const string cr_data = "mac1\rmac2\r";
    InputHandler::parse_bytes_to_entries(cr_data, entries);
    CHECK(entries.size() == 2);
    CHECK(entries[0].ending == LE_CR && entries[1].ending == LE_CR);
    CHECK(InputHandler::entries_to_bytes(entries) == cr_data);

    /* 4. Single line without trailing newline */
    const string single_no_nl = "[10:01:00] ERROR no newline at EOF";
    InputHandler::parse_bytes_to_entries(single_no_nl, entries);
    CHECK(entries.size() == 1);
    CHECK(entries[0].content == single_no_nl);
    CHECK(entries[0].ending == LE_NONE);
    CHECK(InputHandler::entries_to_bytes(entries) == single_no_nl);

    /* 5. Mixed endings + unusual bytes + literal {IP} + embedded '\0' + disk round-trip */
    string mixed_data = "";
    mixed_data += "[10:01:00] ERROR Connection timeout at server 192.168.1.10\r\n";
    mixed_data += "literal {IP} {TIME}\t\"quoted\"\xC3\xA9\n";
    mixed_data += "raw_cr_line\r";
    mixed_data += "embedded_nul_";
    mixed_data.push_back('\0');
    mixed_data += "_end_no_newline";

    const string path_in = "bin/tmp_p2_mixed_in.log";
    const string path_out = "bin/tmp_p2_mixed_out.log";
    string err;

    CHECK(InputHandler::write_raw_bytes(path_in, mixed_data, err));

    size_t orig_size = 0;
    CHECK(InputHandler::read_log_file(path_in, entries, orig_size, err));
    CHECK(orig_size == mixed_data.size());
    CHECK(entries.size() == 4);
    CHECK(entries[0].ending == LE_CRLF);
    CHECK(entries[1].ending == LE_LF);
    CHECK(entries[2].ending == LE_CR);
    CHECK(entries[3].ending == LE_NONE);

    CHECK(InputHandler::write_log_file(path_out, entries, err));
    string restored_bytes;
    CHECK(InputHandler::read_raw_bytes(path_out, restored_bytes, err));
    CHECK(restored_bytes.size() == mixed_data.size());
    CHECK(restored_bytes == mixed_data);

    /* Verify readable LineEnding labels */
    CHECK(line_ending_to_string(LE_NONE) == "NONE");
    CHECK(line_ending_to_string(LE_LF) == "LF");
    CHECK(line_ending_to_string(LE_CRLF) == "CRLF");
    CHECK(line_ending_to_string(LE_CR) == "CR");

    remove(path_in.c_str());
    remove(path_out.c_str());
}

/*
 * Test Suite: test_multi_file_and_queue_pipeline
 *   Writes two temporary log files (.log and .txt), loads them sequentially
 *   via read_multiple_log_files, feeds them into Queue<RawLogEntry>, and
 *   confirms strict FIFO ordering and exact total byte size (FR-01, FR-02).
 */
void test_multi_file_and_queue_pipeline() {
    const string p1 = "bin/tmp_p2_part1.log";
    const string p2 = "bin/tmp_p2_part2.txt";
    const string data1 = "first_a\nfirst_b\r\n";
    const string data2 = "second_a\nsecond_b";
    string err;

    CHECK(InputHandler::write_raw_bytes(p1, data1, err));
    CHECK(InputHandler::write_raw_bytes(p2, data2, err));

    DynamicArray<string> paths;
    paths.push_back(p1);
    paths.push_back(p2);

    DynamicArray<RawLogEntry> combined;
    size_t total_size = 0;
    CHECK(InputHandler::read_multiple_log_files(paths, combined, total_size, err));
    CHECK(total_size == data1.size() + data2.size());
    CHECK(combined.size() == 4);

    Queue<RawLogEntry> q;
    InputHandler::enqueue_entries(combined, q);
    CHECK(q.size() == 4);

    RawLogEntry e0 = q.dequeue();
    RawLogEntry e1 = q.dequeue();
    RawLogEntry e2 = q.dequeue();
    RawLogEntry e3 = q.dequeue();
    CHECK(q.empty());

    CHECK(e0.content == "first_a" && e0.ending == LE_LF);
    CHECK(e1.content == "first_b" && e1.ending == LE_CRLF);
    CHECK(e2.content == "second_a" && e2.ending == LE_LF);
    CHECK(e3.content == "second_b" && e3.ending == LE_NONE);

    /* Ensure error in second file clears partial output cleanly. */
    paths.push_back("bin/missing_third.log");
    CHECK(!InputHandler::read_multiple_log_files(paths, combined, total_size, err));
    CHECK(combined.empty());
    CHECK(total_size == 0);

    remove(p1.c_str());
    remove(p2.c_str());
}

}  // namespace

/*
 * Function: main
 *   Executes all Phase 2.1 unit test suites and exits 0 only if every
 *   assertion passes.
 */
int main() {
    cout << "=== ILCDE Phase 2.1 Core Types & InputHandler Test Suite ===\n";
    bool all_ok = true;
    all_ok &= run_suite("Extension Validation & Error Handling (FR-01/FR-14)", test_extension_and_error_handling);
    all_ok &= run_suite("Empty File Handling (TC-07)", test_empty_file);
    all_ok &= run_suite("Line Endings & Byte-Exact Identity (TC-09/NFR-02)", test_line_endings_and_byte_identity);
    all_ok &= run_suite("Multi-File Reading & Queue Pipeline (FR-01/FR-02)", test_multi_file_and_queue_pipeline);

    cout << "------------------------------------------------------------\n"
         << "Total assertions: " << g_total_assertions
         << ", Failed: " << g_failed_assertions << '\n';
    return all_ok ? 0 : 1;
}
