/*
 * File: tests/test_phase2.cpp
 * Purpose:
 *   Unit test suite for Phase 2 core pipeline modules.
 *   Tests Phase 2.1 (core types and binary-exact InputHandler),
 *   Phase 2.2 (deterministic Preprocessor tokenizer & variable normalizer),
 *   and Phase 2.3 (PatternDeduplicator & binary IRSerializer):
 *     - Supported extension validation (.log/.txt) and FR-14 error handling
 *     - 0-byte empty file handling (SRS TC-07)
 *     - Byte-exact preservation of LF, CRLF, CR, NONE, blank lines, and
 *       unusual characters including literal "{IP}" and embedded '\0' (TC-09)
 *     - Multi-file sequential reading and FIFO Queue buffering (FR-01, FR-02)
 *     - SRS Section 1.2 / 2.2 / FR-04 / 6.2.C template recognition examples
 *     - All variable types: TIME (ISO/Apache/Syslog/Clock), UUID, IPv4,
 *       HEX, signed/float ID, and identifier preservation (eth0, sha256)
 *     - Escape-safe 0x1F sentinel handling, error detection, and end-to-end
 *       InputHandler -> Queue -> Preprocessor -> Reconstruct round-trip
 *     - Two-tier deduplication (exact dups + template repeats) and ranking
 *     - End-to-end forced hash collision safety (FR-05)
 *     - IRSerializer VarInt continuation (ref_id >= 16), size reduction,
 *       and strict rejection of corrupted IR streams
 *     - Complete Phase 2 disk-to-disk pipeline round-trip verification
 *
 * Note:
 *   Written with ZERO templates (uses concrete TestFunc function pointers)
 *   per the global coding style rules in AGENTS.md.
 */

#include <chrono>
#include <cstdio>
#include <iostream>
#include <string>

#include "core/deduplicator.hpp"
#include "core/input_handler.hpp"
#include "core/ir_serializer.hpp"
#include "core/preprocessor.hpp"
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

/*
 * Test Suite: test_preprocessor_srs_examples
 *   Verifies that the exact log examples from SRS Section 1.2, Section 2.2.C,
 *   FR-04, and Section 6.2.C produce identical shared templates, readable
 *   placeholder strings, exact slot counts, and lossless reconstructions.
 */
void test_preprocessor_srs_examples() {
    /* SRS Section 1.2 */
    RawLogEntry s1("[10:01:00] ERROR Connection timeout at server 192.168.1.10", LE_LF);
    RawLogEntry s2("[10:02:00] ERROR Connection timeout at server 192.168.1.11", LE_LF);
    RawLogEntry s3("[10:03:00] ERROR Connection timeout at server 192.168.1.12", LE_LF);

    NormalizedEntry n1, n2, n3;
    Preprocessor::normalize_entry(s1, n1);
    Preprocessor::normalize_entry(s2, n2);
    Preprocessor::normalize_entry(s3, n3);

    CHECK(n1.normalized_template == n2.normalized_template);
    CHECK(n2.normalized_template == n3.normalized_template);
    CHECK(Preprocessor::format_template_for_display(n1.normalized_template) ==
          "[{TIME}] ERROR Connection timeout at server {IP}");
    CHECK(Preprocessor::count_template_slots(n1.normalized_template) == 2);
    CHECK(n1.params.size() == 2);
    CHECK(n1.params[0] == "10:01:00" && n1.params[1] == "192.168.1.10");
    CHECK(n3.params[0] == "10:03:00" && n3.params[1] == "192.168.1.12");

    RawLogEntry rebuilt;
    string err;
    CHECK(Preprocessor::reconstruct_entry(n1, rebuilt, err));
    CHECK(rebuilt.content == s1.content && rebuilt.ending == s1.ending);
    CHECK(Preprocessor::reconstruct_entry(n2, rebuilt, err));
    CHECK(rebuilt.content == s2.content);

    /* SRS Section 2.2.C */
    RawLogEntry u1("User 102 logged in from 192.168.1.5", LE_CRLF);
    RawLogEntry u2("User 103 logged in from 192.168.1.8", LE_CRLF);
    NormalizedEntry nu1, nu2;
    Preprocessor::normalize_entry(u1, nu1);
    Preprocessor::normalize_entry(u2, nu2);
    CHECK(nu1.normalized_template == nu2.normalized_template);
    CHECK(Preprocessor::format_template_for_display(nu1.normalized_template) ==
          "User {ID} logged in from {IP}");
    CHECK(Preprocessor::reconstruct_entry(nu1, rebuilt, err));
    CHECK(rebuilt.content == u1.content && rebuilt.ending == LE_CRLF);

    /* SRS FR-04 */
    RawLogEntry f1("Connection established with user 101", LE_LF);
    RawLogEntry f2("Connection established with user 102", LE_LF);
    NormalizedEntry nf1, nf2;
    Preprocessor::normalize_entry(f1, nf1);
    Preprocessor::normalize_entry(f2, nf2);
    CHECK(nf1.normalized_template == nf2.normalized_template);
    CHECK(Preprocessor::format_template_for_display(nf1.normalized_template) ==
          "Connection established with user {ID}");

    /* SRS Section 6.2.C (HH:MM short clock time) */
    RawLogEntry c1("[10:00] User 101 logged in", LE_LF);
    NormalizedEntry nc1;
    Preprocessor::normalize_entry(c1, nc1);
    CHECK(Preprocessor::format_template_for_display(nc1.normalized_template) ==
          "[{TIME}] User {ID} logged in");
    CHECK(nc1.params.size() == 2);
    CHECK(nc1.params[0] == "10:00" && nc1.params[1] == "101");
    CHECK(Preprocessor::reconstruct_entry(nc1, rebuilt, err));
    CHECK(rebuilt.content == c1.content);
}

/*
 * Test Suite: test_preprocessor_all_variable_types
 *   Checks ISO-8601, slash date, Apache CLF, Syslog (2-digit and space-padded
 *   1-digit day), UUID, IPv4+port, invalid IPv4/multi-dot rejection, hex
 *   literals, signed/float IDs, and preservation of word-embedded tokens.
 */
void test_preprocessor_all_variable_types() {
    NormalizedEntry norm;
    RawLogEntry rebuilt;
    string err;

    /* ISO-8601 with fractional seconds and Z */
    RawLogEntry iso1("2026-12-20T15:04:09.123Z INFO req=550e8400-e29b-41d4-a716-446655440000", LE_LF);
    Preprocessor::normalize_entry(iso1, norm);
    CHECK(Preprocessor::format_template_for_display(norm.normalized_template) ==
          "{TIME} INFO req={UUID}");
    CHECK(norm.params[0] == "2026-12-20T15:04:09.123Z");
    CHECK(norm.params[1] == "550e8400-e29b-41d4-a716-446655440000");
    CHECK(Preprocessor::reconstruct_entry(norm, rebuilt, err) && rebuilt.content == iso1.content);

    /* ISO-8601 with space separator and +HH:MM timezone */
    RawLogEntry iso2("2026-12-20 15:04:09+05:00 WARN addr=0x7ffee4b2 offset=-42 ms=12.75", LE_LF);
    Preprocessor::normalize_entry(iso2, norm);
    CHECK(Preprocessor::format_template_for_display(norm.normalized_template) ==
          "{TIME} WARN addr={HEX} offset={ID} ms={ID}");
    CHECK(norm.params.size() == 4);
    CHECK(norm.params[0] == "2026-12-20 15:04:09+05:00");
    CHECK(norm.params[1] == "0x7ffee4b2");
    CHECK(norm.params[2] == "-42");
    CHECK(norm.params[3] == "12.75");
    CHECK(Preprocessor::reconstruct_entry(norm, rebuilt, err) && rebuilt.content == iso2.content);

    /* Slash date */
    RawLogEntry slash("Date=2026/12/20 peer=10.0.0.8:8080", LE_LF);
    Preprocessor::normalize_entry(slash, norm);
    CHECK(Preprocessor::format_template_for_display(norm.normalized_template) ==
          "Date={TIME} peer={IP}:{ID}");
    CHECK(Preprocessor::reconstruct_entry(norm, rebuilt, err) && rebuilt.content == slash.content);

    /* Apache Common Log format */
    RawLogEntry apache("127.0.0.1 - - [20/Dec/2026:15:04:09 +0500] GET /index", LE_LF);
    Preprocessor::normalize_entry(apache, norm);
    CHECK(Preprocessor::format_template_for_display(norm.normalized_template) ==
          "{IP} - - [{TIME}] GET /index");
    CHECK(norm.params[1] == "20/Dec/2026:15:04:09 +0500");
    CHECK(Preprocessor::reconstruct_entry(norm, rebuilt, err) && rebuilt.content == apache.content);

    /* Syslog format (2-digit day and space-padded 1-digit day) */
    RawLogEntry sys1("Dec 20 15:04:09 web01 kernel: ready", LE_LF);
    RawLogEntry sys2("Dec  5 08:01:02 web01 kernel: ready", LE_LF);
    NormalizedEntry ns1, ns2;
    Preprocessor::normalize_entry(sys1, ns1);
    Preprocessor::normalize_entry(sys2, ns2);
    CHECK(ns1.normalized_template == ns2.normalized_template);
    CHECK(Preprocessor::format_template_for_display(ns1.normalized_template) ==
          "{TIME} web01 kernel: ready");
    CHECK(Preprocessor::reconstruct_entry(ns2, rebuilt, err) && rebuilt.content == sys2.content);

    /* Invalid IPv4, multi-dot version, and embedded identifiers stay intact */
    RawLogEntry keep("eth0 sha256 v2 3f8a9b badip=999.1.2.3 five=1.2.3.4.5 ver=1.2.3", LE_LF);
    Preprocessor::normalize_entry(keep, norm);
    CHECK(norm.params.empty());
    CHECK(norm.normalized_template == keep.content);
    CHECK(Preprocessor::reconstruct_entry(norm, rebuilt, err) && rebuilt.content == keep.content);
}

/*
 * Test Suite: test_preprocessor_escape_safety_and_errors
 *   Verifies that literal "{IP}", "{TIME}", raw 0x1F sentinel bytes,
 *   embedded '\0' bytes, empty lines, and UTF-8 bytes survive normalization
 *   and reconstruction verbatim (TC-09), and checks malformed-template errors.
 */
void test_preprocessor_escape_safety_and_errors() {
    string tricky = "literal {IP} {TIME} {ID} ";
    tricky.push_back(SENTINEL_CHAR);
    tricky.push_back(SENTINEL_CHAR);
    tricky += " ip=192.168.0.1 nul=";
    tricky.push_back('\0');
    tricky += " utf8=\xC3\xA9";

    RawLogEntry raw(tricky, LE_CRLF);
    NormalizedEntry norm;
    Preprocessor::normalize_entry(raw, norm);

    /* Only the real IPv4 address should occupy a parameter slot. */
    CHECK(Preprocessor::count_template_slots(norm.normalized_template) == 1);
    CHECK(norm.params.size() == 1);
    CHECK(norm.params[0] == "192.168.0.1");

    RawLogEntry rebuilt;
    string err;
    CHECK(Preprocessor::reconstruct_entry(norm, rebuilt, err));
    CHECK(rebuilt.content.size() == tricky.size());
    CHECK(rebuilt.content == tricky);
    CHECK(rebuilt.ending == LE_CRLF);

    /* Empty string line */
    RawLogEntry empty_raw("", LE_LF);
    Preprocessor::normalize_entry(empty_raw, norm);
    CHECK(norm.normalized_template.empty());
    CHECK(norm.params.empty());
    CHECK(Preprocessor::reconstruct_entry(norm, rebuilt, err));
    CHECK(rebuilt.content.empty() && rebuilt.ending == LE_LF);

    /* Malformed sentinel error checks */
    DynamicArray<string> pool;
    string out;
    size_t cursor = 0;

    string truncated = "abc";
    truncated.push_back(SENTINEL_CHAR);
    CHECK(!Preprocessor::reconstruct_line(truncated, pool, cursor, out, err));
    CHECK(!err.empty());

    string bad_tag = "abc";
    bad_tag.push_back(SENTINEL_CHAR);
    bad_tag.push_back((char)99);
    cursor = 0;
    CHECK(!Preprocessor::reconstruct_line(bad_tag, pool, cursor, out, err));
    CHECK(!err.empty());

    string missing_param = "user=";
    missing_param.push_back(SENTINEL_CHAR);
    missing_param.push_back((char)PARAM_ID);
    cursor = 0;
    CHECK(!Preprocessor::reconstruct_line(missing_param, pool, cursor, out, err));
    CHECK(!err.empty());

    /* Extra unused param in NormalizedEntry must be flagged. */
    NormalizedEntry mismatch;
    mismatch.normalized_template = "no slots here";
    mismatch.params.push_back("extra");
    CHECK(!Preprocessor::reconstruct_entry(mismatch, rebuilt, err));
    CHECK(!err.empty());
}

/*
 * Test Suite: test_phase2_file_to_preprocessor_roundtrip
 *   End-to-end verification combining Phase 2.1 (InputHandler + Queue) and
 *   Phase 2.2 (Preprocessor) across mixed line endings and variable fields.
 */
void test_phase2_file_to_preprocessor_roundtrip() {
    const string path = "bin/tmp_p22_roundtrip.log";
    string sample = "";
    sample += "[10:01:00] ERROR Connection timeout at server 192.168.1.10\r\n";
    sample += "[10:02:00] ERROR Connection timeout at server 192.168.1.11\n";
    sample += "2026-12-20T15:04:09Z INFO user=101 uuid=550e8400-e29b-41d4-a716-446655440000\r\n";
    sample += "literal {IP} raw_sep=";
    sample.push_back(SENTINEL_CHAR);
    sample += " addr=0xDEAD no_trailing_nl";

    string err;
    CHECK(InputHandler::write_raw_bytes(path, sample, err));

    DynamicArray<RawLogEntry> loaded;
    size_t orig_size = 0;
    CHECK(InputHandler::read_log_file(path, loaded, orig_size, err));
    CHECK(orig_size == sample.size());

    Queue<RawLogEntry> q;
    InputHandler::enqueue_entries(loaded, q);

    DynamicArray<RawLogEntry> queued_entries;
    while (!q.empty()) {
        queued_entries.push_back(q.dequeue());
    }

    DynamicArray<NormalizedEntry> normalized;
    Preprocessor::normalize_all(queued_entries, normalized);
    CHECK(normalized.size() == 4);
    CHECK(normalized[0].normalized_template == normalized[1].normalized_template);

    DynamicArray<RawLogEntry> restored_entries;
    for (size_t i = 0; i < normalized.size(); ++i) {
        RawLogEntry r;
        CHECK(Preprocessor::reconstruct_entry(normalized[i], r, err));
        restored_entries.push_back(r);
    }

    string rebuilt_bytes = InputHandler::entries_to_bytes(restored_entries);
    CHECK(rebuilt_bytes.size() == sample.size());
    CHECK(rebuilt_bytes == sample);

    remove(path.c_str());
}

/*
 * Test Suite: test_deduplicator_tiers_and_ranking
 *   Verifies empty input, exact-duplicate detection (FR-06), template-based
 *   deduplication (FR-07/FR-08), frequency ranking via Phase 1 merge_sort,
 *   and lossless expansion back to original RawLogEntry objects.
 */
void test_deduplicator_tiers_and_ranking() {
    DynamicArray<RawLogEntry> empty_in;
    DeduplicatedStream stream;
    PatternDeduplicator::deduplicate(empty_in, stream);
    CHECK(stream.total_entries == 0);
    CHECK(stream.templates.empty());
    CHECK(stream.records.empty());
    CHECK(stream.param_pool.empty());

    DynamicArray<RawLogEntry> logs;
    /* 4 entries sharing Template T0 (1 exact duplicate with different ending!) */
    logs.push_back(RawLogEntry("[10:01:00] ERROR Connection timeout at server 192.168.1.10", LE_LF));
    logs.push_back(RawLogEntry("[10:02:00] ERROR Connection timeout at server 192.168.1.11", LE_LF));
    logs.push_back(RawLogEntry("[10:03:00] ERROR Connection timeout at server 192.168.1.12", LE_LF));
    logs.push_back(RawLogEntry("[10:01:00] ERROR Connection timeout at server 192.168.1.10", LE_CRLF));
    /* 2 entries sharing Template T1 */
    logs.push_back(RawLogEntry("User 101 logged in from 10.0.0.1", LE_LF));
    logs.push_back(RawLogEntry("User 102 logged in from 10.0.0.2", LE_LF));
    /* 1 unique entry forming Template T2 */
    logs.push_back(RawLogEntry("Server started successfully", LE_NONE));

    PatternDeduplicator::deduplicate(logs, stream);
    CHECK(stream.total_entries == 7);
    CHECK(stream.templates.size() == 3);
    CHECK(stream.exact_dup_count == 1);
    CHECK(stream.template_repeat_count == 3);
    /* T0 has 3 non-dup entries x 2 params + T1 has 2 entries x 2 params = 10 params */
    CHECK(stream.param_pool.size() == 10);

    /* Frequency ranking must order T0 (4x) -> T1 (2x) -> T2 (1x). */
    DynamicArray<TemplateRankItem> ranked;
    PatternDeduplicator::get_sorted_template_stats(stream, ranked);
    CHECK(ranked.size() == 3);
    CHECK(ranked[0].count == 4 && ranked[0].template_id == 0);
    CHECK(ranked[0].display_template == "[{TIME}] ERROR Connection timeout at server {IP}");
    CHECK(ranked[1].count == 2 && ranked[1].template_id == 1);
    CHECK(ranked[2].count == 1 && ranked[2].template_id == 2);

    /* Expand back and confirm exact content AND line endings (including LE_CRLF on dup!). */
    DynamicArray<RawLogEntry> rebuilt;
    string err;
    CHECK(PatternDeduplicator::expand_to_entries(stream, rebuilt, err));
    CHECK(rebuilt.size() == logs.size());
    for (size_t i = 0; i < logs.size(); ++i) {
        CHECK(rebuilt[i].content == logs[i].content);
        CHECK(rebuilt[i].ending == logs[i].ending);
    }
}

/*
 * Test Suite: test_deduplicator_hash_collision_safety
 *   Runs PatternDeduplicator with ALL keys forced onto the exact same hash
 *   bucket (0xCAFEBABE) to prove FR-05 collision handling works end-to-end.
 */
void test_deduplicator_hash_collision_safety() {
    DynamicArray<RawLogEntry> logs;
    for (int round = 0; round < 5; ++round) {
        logs.push_back(RawLogEntry("Alpha error code " + to_string(round), LE_LF));
        logs.push_back(RawLogEntry("Beta warning code " + to_string(round), LE_LF));
        logs.push_back(RawLogEntry("Gamma info user 42", LE_LF));  /* exact dup after round 0 */
        logs.push_back(RawLogEntry("Delta host 192.168.1." + to_string(round), LE_LF));
        logs.push_back(RawLogEntry("Epsilon status OK", LE_LF));    /* exact dup after round 0 */
        logs.push_back(RawLogEntry("Zeta addr 0x" + to_string(10 + round), LE_CRLF));
    }

    DeduplicatedStream stream;
    PatternDeduplicator::deduplicate(logs, stream, true);

    CHECK(stream.total_entries == 30);
    CHECK(stream.templates.size() == 6);
    CHECK(stream.exact_dup_count == 8);      /* 4 dup Gamma + 4 dup Epsilon */
    CHECK(stream.template_repeat_count == 16);

    DynamicArray<RawLogEntry> rebuilt;
    string err;
    CHECK(PatternDeduplicator::expand_to_entries(stream, rebuilt, err));
    CHECK(rebuilt.size() == logs.size());
    for (size_t i = 0; i < logs.size(); ++i) {
        CHECK(rebuilt[i].content == logs[i].content);
        CHECK(rebuilt[i].ending == logs[i].ending);
    }
}

/*
 * Test Suite: test_ir_serializer_roundtrip_and_corruption
 *   Tests empty stream serialization, multi-template (>= 25 templates so
 *   ref_id >= 16 VarInt continuation is exercised), size savings on
 *   repetitive logs, and strict rejection of corrupted IR buffers.
 */
void test_ir_serializer_roundtrip_and_corruption() {
    string ir_bytes;
    string err;
    DeduplicatedStream decoded;

    /* 1. Empty stream round-trip */
    DeduplicatedStream empty_stream;
    CHECK(IRSerializer::serialize(empty_stream, ir_bytes, err));
    CHECK(!ir_bytes.empty());
    CHECK(IRSerializer::deserialize(ir_bytes, decoded, err));
    CHECK(decoded.total_entries == 0 && decoded.templates.empty() && decoded.param_pool.empty());

    /* 2. 25 distinct templates + repeated exact dups (exercises ref_id >= 16 continuation!) */
    DynamicArray<RawLogEntry> logs;
    for (int t = 0; t < 25; ++t) {
        logs.push_back(RawLogEntry("TemplateTag" + to_string(t) + " msg value=" + to_string(t), LE_LF));
    }
    for (int r = 0; r < 60; ++r) {
        int tid = r % 25;
        logs.push_back(RawLogEntry("[12:00:" + (r < 10 ? string("0") : string("")) + to_string(r) +
                                   "] TemplateTag" + to_string(tid) + " repeat=" + to_string(r), LE_CRLF));
    }
    for (int d = 0; d < 40; ++d) {
        logs.push_back(RawLogEntry("TemplateTag20 msg value=20", LE_LF)); /* exact dup of index 20 (>16) */
    }

    DeduplicatedStream stream;
    PatternDeduplicator::deduplicate(logs, stream);
    CHECK(stream.templates.size() >= 25);
    CHECK(stream.exact_dup_count == 40);

    CHECK(IRSerializer::serialize(stream, ir_bytes, err));
    CHECK(IRSerializer::deserialize(ir_bytes, decoded, err));
    CHECK(decoded.total_entries == stream.total_entries);
    CHECK(decoded.templates.size() == stream.templates.size());
    CHECK(decoded.exact_dup_count == stream.exact_dup_count);
    CHECK(decoded.template_repeat_count == stream.template_repeat_count);
    CHECK(decoded.param_pool.size() == stream.param_pool.size());

    DynamicArray<RawLogEntry> rebuilt;
    CHECK(PatternDeduplicator::expand_to_entries(decoded, rebuilt, err));
    CHECK(InputHandler::entries_to_bytes(rebuilt) == InputHandler::entries_to_bytes(logs));

    /* 3. Verify IR alone is smaller than raw bytes on repetitive logs */
    DynamicArray<RawLogEntry> rep_logs;
    for (int i = 0; i < 100; ++i) {
        string sec = (i % 60 < 10 ? "0" : "") + to_string(i % 60);
        rep_logs.push_back(RawLogEntry("[10:01:" + sec + "] ERROR Connection timeout at server 192.168.1." +
                                      to_string(i % 250) + " req=" + to_string(1000 + i), LE_LF));
    }
    string raw_rep = InputHandler::entries_to_bytes(rep_logs);
    DeduplicatedStream rep_stream;
    PatternDeduplicator::deduplicate(rep_logs, rep_stream);
    string rep_ir;
    CHECK(IRSerializer::serialize(rep_stream, rep_ir, err));
    CHECK(rep_ir.size() < raw_rep.size());
    cout << "    [INFO] Repetitive 100-line sample: raw=" << raw_rep.size()
         << " B -> IR=" << rep_ir.size() << " B ("
         << (100.0 * (double)(raw_rep.size() - rep_ir.size()) / (double)raw_rep.size())
         << "% smaller before LZ77!)\n";

    /* 4. Corrupted IR stream rejection checks */
    string bad_magic = ir_bytes;
    bad_magic[0] = 'X';
    CHECK(!IRSerializer::deserialize(bad_magic, decoded, err));

    string truncated = ir_bytes.substr(0, ir_bytes.size() / 2);
    CHECK(!IRSerializer::deserialize(truncated, decoded, err));

    string trailing = ir_bytes;
    trailing.push_back('\x42');
    CHECK(!IRSerializer::deserialize(trailing, decoded, err));

    /* Forward exact-dup reference (entry 0 referencing entry 0) must fail. */
    string bad_fwd;
    bad_fwd.push_back('I');
    bad_fwd.push_back('R');
    bad_fwd.push_back('\x01');
    IRSerializer::write_varint(0, bad_fwd); /* 0 templates */
    IRSerializer::write_varint(1, bad_fwd); /* 1 record */
    IRSerializer::write_varint(0, bad_fwd); /* 0 params */
    bad_fwd.push_back((char)0x80U);         /* EXACT_DUP ref_id=0 at index 0 */
    CHECK(!IRSerializer::deserialize(bad_fwd, decoded, err));

    /* Out-of-bounds template ID must fail. */
    string bad_tpl_id;
    bad_tpl_id.push_back('I');
    bad_tpl_id.push_back('R');
    bad_tpl_id.push_back('\x01');
    IRSerializer::write_varint(1, bad_tpl_id);
    IRSerializer::write_varint(1, bad_tpl_id);
    IRSerializer::write_varint(0, bad_tpl_id);
    IRSerializer::write_varint(2, bad_tpl_id);
    bad_tpl_id += "hi";
    bad_tpl_id.push_back((char)0x01U);      /* TEMPLATE_INST ref_id=1 (>= 1) */
    CHECK(!IRSerializer::deserialize(bad_tpl_id, decoded, err));

    /* Mismatched param count must fail. */
    string bad_params;
    bad_params.push_back('I');
    bad_params.push_back('R');
    bad_params.push_back('\x01');
    IRSerializer::write_varint(1, bad_params);
    IRSerializer::write_varint(1, bad_params);
    IRSerializer::write_varint(1, bad_params); /* claims 1 param, template has 0 slots */
    IRSerializer::write_varint(2, bad_params);
    bad_params += "hi";
    bad_params.push_back((char)0x00U);
    IRSerializer::write_varint(1, bad_params);
    bad_params.push_back('x');
    CHECK(!IRSerializer::deserialize(bad_params, decoded, err));
}

/*
 * Test Suite: test_phase2_complete_pipeline_end_to_end
 *   Executes the full Phase 2 disk-to-disk round-trip:
 *     InputHandler -> PatternDeduplicator -> IRSerializer
 *     -> deserialize -> expand_to_entries -> InputHandler::write_log_file
 *   verifying 100% byte-for-byte identity across mixed endings, blank lines,
 *   all 5 variable types, exact duplicates, literal "{IP}", 0x1F, and '\0'.
 */
void test_phase2_complete_pipeline_end_to_end() {
    const string path_in = "bin/tmp_p2_e2e_in.log";
    const string path_out = "bin/tmp_p2_e2e_out.log";

    string payload = "";
    payload += "[10:01:00] ERROR Connection timeout at server 192.168.1.10\r\n";
    payload += "[10:02:00] ERROR Connection timeout at server 192.168.1.11\r\n";
    payload += "[10:01:00] ERROR Connection timeout at server 192.168.1.10\n";
    payload += "\r\n";
    payload += "2026-12-20T15:11:57.456Z INFO req=550e8400-e29b-41d4-a716-446655440000 addr=0xBEEF latency=12.5\n";
    payload += "literal {IP} {TIME} sep=";
    payload.push_back(SENTINEL_CHAR);
    payload += " nul=";
    payload.push_back('\0');
    payload += " end\r";
    payload += "final line no newline 42";

    string err;
    CHECK(InputHandler::write_raw_bytes(path_in, payload, err));

    DynamicArray<RawLogEntry> input_entries;
    size_t orig_size = 0;
    CHECK(InputHandler::read_log_file(path_in, input_entries, orig_size, err));
    CHECK(orig_size == payload.size());

    DeduplicatedStream stream;
    PatternDeduplicator::deduplicate(input_entries, stream);

    string ir_bytes;
    CHECK(IRSerializer::serialize(stream, ir_bytes, err));

    DeduplicatedStream decoded_stream;
    CHECK(IRSerializer::deserialize(ir_bytes, decoded_stream, err));

    DynamicArray<RawLogEntry> output_entries;
    CHECK(PatternDeduplicator::expand_to_entries(decoded_stream, output_entries, err));

    CHECK(InputHandler::write_log_file(path_out, output_entries, err));

    string restored_bytes;
    CHECK(InputHandler::read_raw_bytes(path_out, restored_bytes, err));
    CHECK(restored_bytes.size() == payload.size());
    CHECK(restored_bytes == payload);

    remove(path_in.c_str());
    remove(path_out.c_str());
}

}  // namespace

/*
 * Function: main
 *   Executes all Phase 2.1, Phase 2.2, and Phase 2.3 unit test suites and
 *   exits 0 only if every assertion passes.
 */
int main() {
    cout << "=== ILCDE Phase 2 (2.1 + 2.2 + 2.3) Unit Test Suite ===\n";
    bool all_ok = true;
    all_ok &= run_suite("P2.1 Extension Validation & Error Handling (FR-01/FR-14)", test_extension_and_error_handling);
    all_ok &= run_suite("P2.1 Empty File Handling (TC-07)", test_empty_file);
    all_ok &= run_suite("P2.1 Line Endings & Byte-Exact Identity (TC-09/NFR-02)", test_line_endings_and_byte_identity);
    all_ok &= run_suite("P2.1 Multi-File Reading & Queue Pipeline (FR-01/FR-02)", test_multi_file_and_queue_pipeline);
    all_ok &= run_suite("P2.2 Preprocessor SRS Examples (FR-03/FR-04)", test_preprocessor_srs_examples);
    all_ok &= run_suite("P2.2 Preprocessor All Variable Types (TC-02/TC-03)", test_preprocessor_all_variable_types);
    all_ok &= run_suite("P2.2 Preprocessor Escape Safety & Errors (TC-09)", test_preprocessor_escape_safety_and_errors);
    all_ok &= run_suite("P2.2 File -> Queue -> Preprocessor Round-Trip", test_phase2_file_to_preprocessor_roundtrip);
    all_ok &= run_suite("P2.3 Deduplicator Two-Tier & Ranking (FR-06..FR-08)", test_deduplicator_tiers_and_ranking);
    all_ok &= run_suite("P2.3 Deduplicator Collision Safety (FR-05)", test_deduplicator_hash_collision_safety);
    all_ok &= run_suite("P2.3 IRSerializer Round-Trip & Corruption Checks", test_ir_serializer_roundtrip_and_corruption);
    all_ok &= run_suite("P2.3 Complete Phase 2 End-to-End Disk Round-Trip", test_phase2_complete_pipeline_end_to_end);

    cout << "-------------------------------------------------------\n"
         << "Total assertions: " << g_total_assertions
         << ", Failed: " << g_failed_assertions << '\n';
    return all_ok ? 0 : 1;
}
