/*
 * File: tests/test_system.cpp
 * Purpose:
 *   End-to-end system verification suite covering all 10 SRS Section 9.2
 *   test scenarios (TC-01 through TC-10) plus CLIApp and ConsoleMenu
 *   verification, explicitly organized into three categories required by
 *   the course Project Expectations (DSA_Project_Ideas.docx #6):
 *     - GROUP 1: NORMAL SCENARIOS
 *     - GROUP 2: BOUNDARY SCENARIOS
 *     - GROUP 3: INVALID-INPUT SCENARIOS
 *
 * Note:
 *   Written with ZERO templates (uses concrete TestFunc function pointers)
 *   per the global coding style rules in AGENTS.md.
 */

#include <chrono>
#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>

#include "cli/benchmark.hpp"
#include "cli/cli_app.hpp"
#include "cli/console_menu.hpp"
#include "core/binary_format.hpp"
#include "core/deduplicator.hpp"
#include "core/engine.hpp"
#include "core/input_handler.hpp"
#include "core/types.hpp"
#include "ds/dynamic_array.hpp"

using namespace std;
using namespace ilcde;

namespace {

int g_total_assertions = 0;
int g_failed_assertions = 0;

/*
 * Function: check
 *   Tracks a single assertion result and prints failure details to cerr.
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
 *   Executes one named system test suite, measures elapsed time in ms,
 *   and prints a concise pass/fail summary row.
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
 * Helper: call_cli
 *   Invokes CLIApp::run using writable std::string buffers so no const-char*
 *   to char* casts are needed under strict -Wall -Wextra -Werror flags.
 */
int call_cli(DynamicArray<string>& arg_strings) {
    DynamicArray<char*> argv_ptrs;
    argv_ptrs.reserve(arg_strings.size());
    for (size_t i = 0; i < arg_strings.size(); ++i) {
        argv_ptrs.push_back(&arg_strings[i][0]);
    }
    return CLIApp::run((int)argv_ptrs.size(), argv_ptrs.data());
}

/* ==================== GROUP 1: NORMAL SCENARIOS ==================== */

/*
 * TC-01 (Normal):
 *   Compress a highly repetitive log file (datasets/01_highly_repetitive.log)
 *   and confirm exact duplicate elimination, high CR, and exact restoration.
 */
void tc01_repeated_entries_deduplicated() {
    const string in_path = "datasets/01_highly_repetitive.log";
    const string arc_path = "bin/tmp_sys_tc01.ilcde";
    const string out_path = "bin/tmp_sys_tc01.log";
    string err;

    CompressionStats stats;
    CHECK(CompressionEngine::compress_file_intelligent(in_path, arc_path, &stats, err));
    CHECK(stats.total_entries == 1600);
    CHECK(stats.unique_templates == 6);
    CHECK(stats.exact_dup_count == 1594);
    CHECK(stats.dedup_rate_pct > 99.0);
    CHECK(stats.compression_ratio > 10.0);

    CHECK(CompressionEngine::decompress_file(arc_path, out_path, nullptr, err));
    bool equal = false;
    CHECK(CompressionEngine::verify_files_byte_equal(in_path, out_path, equal, err) && equal);

    remove(arc_path.c_str());
    remove(out_path.c_str());
}

/*
 * TC-02 (Normal):
 *   Process entries with different timestamps but identical structures
 *   (datasets/00_srs_example.log) and verify a single shared template.
 */
void tc02_different_timestamps_common_template() {
    const string in_path = "datasets/00_srs_example.log";
    const string arc_path = "bin/tmp_sys_tc02.ilcde";
    const string out_path = "bin/tmp_sys_tc02.log";
    string err;

    CompressionStats stats;
    DeduplicatedStream stream;
    CHECK(CompressionEngine::compress_file_intelligent(in_path, arc_path, &stats, err, &stream));
    CHECK(stats.total_entries == 4);
    CHECK(stats.unique_templates == 1);
    CHECK(stats.template_repeat_count == 3);

    DynamicArray<TemplateRankItem> ranked;
    PatternDeduplicator::get_sorted_template_stats(stream, ranked);
    CHECK(ranked.size() == 1);
    CHECK(ranked[0].display_template == "[{TIME}] ERROR Connection timeout at server {IP}");
    CHECK(ranked[0].count == 4);

    CHECK(CompressionEngine::decompress_file(arc_path, out_path, nullptr, err));
    bool equal = false;
    CHECK(CompressionEngine::verify_files_byte_equal(in_path, out_path, equal, err) && equal);

    remove(arc_path.c_str());
    remove(out_path.c_str());
}

/*
 * TC-03 (Normal):
 *   Process entries with varying IPv4 addresses, UUIDs, timestamps, hex,
 *   and IDs (datasets/02_template_variables.log) and verify all variables
 *   are preserved identically after decompression.
 */
void tc03_different_ips_and_variables_preserved() {
    const string in_path = "datasets/02_template_variables.log";
    const string arc_path = "bin/tmp_sys_tc03.ilcde";
    const string out_path = "bin/tmp_sys_tc03.log";
    string err;

    CompressionStats stats;
    CHECK(CompressionEngine::compress_file_intelligent(in_path, arc_path, &stats, err));
    CHECK(stats.total_entries == 1200);
    CHECK(stats.unique_templates == 10);
    CHECK(stats.dedup_rate_pct > 99.0);

    CHECK(CompressionEngine::decompress_file(arc_path, out_path, nullptr, err));
    bool equal = false;
    CHECK(CompressionEngine::verify_files_byte_equal(in_path, out_path, equal, err) && equal);

    remove(arc_path.c_str());
    remove(out_path.c_str());
}

/*
 * TC-05 (Normal):
 *   Decompress valid Intelligent and Baseline archives across multiple
 *   datasets and verify 100% byte-for-byte identity and matching CRC32.
 */
void tc05_decompress_valid_archives_byte_exact() {
    const char* files[4] = {
        "datasets/00_srs_example.log",
        "datasets/01_highly_repetitive.log",
        "datasets/02_template_variables.log",
        "datasets/04_mixed_realistic.log"
    };

    const string arc_i = "bin/tmp_sys_tc05_i.ilcde";
    const string arc_b = "bin/tmp_sys_tc05_b.ilcde";
    const string out_i = "bin/tmp_sys_tc05_i.log";
    const string out_b = "bin/tmp_sys_tc05_b.log";
    string err;

    for (int f = 0; f < 4; ++f) {
        const string src = files[f];
        CompressionStats ci, cb;
        DecompressionStats di, db;

        CHECK(CompressionEngine::compress_file_intelligent(src, arc_i, &ci, err));
        CHECK(CompressionEngine::compress_file_baseline(src, arc_b, &cb, err));
        CHECK(CompressionEngine::decompress_file(arc_i, out_i, &di, err));
        CHECK(CompressionEngine::decompress_file(arc_b, out_b, &db, err));
        CHECK(di.verified_crc32 == ci.original_crc32);
        CHECK(db.verified_crc32 == cb.original_crc32);

        bool eq_i = false;
        bool eq_b = false;
        CHECK(CompressionEngine::verify_files_byte_equal(src, out_i, eq_i, err) && eq_i);
        CHECK(CompressionEngine::verify_files_byte_equal(src, out_b, eq_b, err) && eq_b);
    }

    remove(arc_i.c_str());
    remove(arc_b.c_str());
    remove(out_i.c_str());
    remove(out_b.c_str());
}

/*
 * TC-10 (Normal):
 *   Compare Baseline (Raw LZ77) vs Intelligent (Dedup+IR+LZ77) across all
 *   4 SRS Section 9.4 dataset categories and print a compact summary table.
 */
void tc10_compare_baseline_vs_intelligent_matrix() {
    const char* datasets[4] = {
        "datasets/01_highly_repetitive.log",
        "datasets/02_template_variables.log",
        "datasets/03_mostly_unique.log",
        "datasets/04_mixed_realistic.log"
    };

    string err;
    cout << "    [INFO] 4-Dataset Benchmark Matrix (Baseline vs Intelligent):\n";
    for (int i = 0; i < 4; ++i) {
        ComparisonResult res;
        CHECK(BenchmarkRunner::compare_file(datasets[i], res, err));
        CHECK(res.baseline_byte_exact && res.intelligent_byte_exact);
        CHECK(res.baseline_comp.archive_total_size > 0);
        CHECK(res.intelligent_comp.archive_total_size > 0);

        cout << "      " << datasets[i]
             << " | Raw=" << res.baseline_comp.original_size << " B"
             << " | IR=" << res.intelligent_comp.ir_size << " B"
             << " | Base=" << res.baseline_comp.archive_total_size
             << " B (" << res.baseline_comp.compression_ratio << "x)"
             << " | Intel=" << res.intelligent_comp.archive_total_size
             << " B (" << res.intelligent_comp.compression_ratio << "x"
             << ", DR=" << res.intelligent_comp.dedup_rate_pct << "%)\n";
    }
}

/*
 * Rubric (Normal):
 *   Exercises ConsoleMenu interactive CRUD & traversal operations (Insert,
 *   Search, Update, Delete, Queue File Load, MergeSort Rank, Stack History,
 *   and Complexity Table) via stream injection.
 */
void rubric_console_menu_crud_and_traversal() {
    string script;
    script += "7\n";                                                    /* DS justification & complexity */
    script += "6\n";                                                    /* DSA Explorer */
    script += "1\n[10:01:00] ERROR Connection timeout at server 1.1.1.1\n";
    script += "1\n[10:02:00] ERROR Connection timeout at server 2.2.2.2\n";
    script += "2\n[12:00:00] ERROR Connection timeout at server 9.9.9.9\n";
    script += "3\n0\n15\n";                                             /* Update T0: 2 -> 15 */
    script += "6\ndatasets/00_srs_example.log\n";                       /* Load 4 lines via FIFO Queue */
    script += "5\n";                                                    /* Traverse & MergeSort Rank + Stack */
    script += "4\n0\n";                                                 /* Delete T0 */
    script += "2\n[10:01:00] ERROR Connection timeout at server 1.1.1.1\n"; /* Search deleted T0 */
    script += "0\n";                                                    /* Back to Main Menu */
    script += "0\n";                                                    /* Exit */

    istringstream fake_in(script);
    ostringstream fake_out;
    int rc = ConsoleMenu::run_interactive(fake_in, fake_out);
    string text = fake_out.str();

    CHECK(rc == 0);
    CHECK(text.find("Data Structure Justifications") != string::npos);
    CHECK(text.find("[INSERTED] Template ID = T0") != string::npos);
    CHECK(text.find("[FOUND] Template ID = T0") != string::npos);
    CHECK(text.find("[UPDATED] T0 frequency changed: 2 -> 15") != string::npos);
    CHECK(text.find("[LOADED] 4 lines") != string::npos);
    CHECK(text.find("T0 [19x]") != string::npos);
    CHECK(text.find("[DELETED] Template T0 removed") != string::npos);
    CHECK(text.find("[Not Found] No active template matches") != string::npos);
}

/* ==================== GROUP 2: BOUNDARY SCENARIOS ==================== */

/*
 * TC-04 (Boundary):
 *   Process a file with zero repeated patterns (datasets/03_mostly_unique.log)
 *   and a single-byte file ("X"), verifying valid output and lossless restore.
 */
void tc04_unique_no_repeated_patterns() {
    const string in_path = "datasets/03_mostly_unique.log";
    const string arc_path = "bin/tmp_sys_tc04.ilcde";
    const string out_path = "bin/tmp_sys_tc04.log";
    string err;

    CompressionStats stats;
    CHECK(CompressionEngine::compress_file_intelligent(in_path, arc_path, &stats, err));
    CHECK(stats.total_entries == 400);
    CHECK(stats.unique_templates == 400);
    CHECK(stats.dedup_rate_pct == 0.0);

    CHECK(CompressionEngine::decompress_file(arc_path, out_path, nullptr, err));
    bool equal = false;
    CHECK(CompressionEngine::verify_files_byte_equal(in_path, out_path, equal, err) && equal);

    /* Single-byte boundary file */
    const string one_in = "bin/tmp_sys_one.log";
    const string one_arc = "bin/tmp_sys_one.ilcde";
    const string one_out = "bin/tmp_sys_one_out.log";
    CHECK(InputHandler::write_raw_bytes(one_in, "X", err));
    CHECK(CompressionEngine::compress_file_intelligent(one_in, one_arc, &stats, err));
    CHECK(stats.original_size == 1 && stats.total_entries == 1);
    CHECK(CompressionEngine::decompress_file(one_arc, one_out, nullptr, err));
    CHECK(CompressionEngine::verify_files_byte_equal(one_in, one_out, equal, err) && equal);

    remove(arc_path.c_str());
    remove(out_path.c_str());
    remove(one_in.c_str());
    remove(one_arc.c_str());
    remove(one_out.c_str());
}

/*
 * TC-07 (Boundary):
 *   Compress and decompress a 0-byte empty file via both CompressionEngine
 *   and CLIApp without crashing.
 */
void tc07_empty_zero_byte_file() {
    const string in_path = "bin/tmp_sys_empty.log";
    const string arc_path = "bin/tmp_sys_empty.ilcde";
    const string out_path = "bin/tmp_sys_empty_out.log";
    string err;

    CHECK(InputHandler::write_raw_bytes(in_path, "", err));

    DynamicArray<string> args_comp;
    args_comp.push_back("ilcde");
    args_comp.push_back("compress");
    args_comp.push_back(in_path);
    args_comp.push_back(arc_path);
    CHECK(call_cli(args_comp) == 0);

    ArchiveHeader hdr;
    CHECK(CompressionEngine::inspect_archive(arc_path, hdr, err));
    CHECK(hdr.is_empty_file() && hdr.original_size == 0 && hdr.compressed_size == 0);

    DynamicArray<string> args_dec;
    args_dec.push_back("ilcde");
    args_dec.push_back("decompress");
    args_dec.push_back(arc_path);
    args_dec.push_back(out_path);
    CHECK(call_cli(args_dec) == 0);

    bool equal = false;
    CHECK(CompressionEngine::verify_files_byte_equal(in_path, out_path, equal, err) && equal);

    remove(in_path.c_str());
    remove(arc_path.c_str());
    remove(out_path.c_str());
}

/*
 * TC-08 (Boundary):
 *   Stress-test on a ~2.5 MB (~40,000 lines) repetitive log dataset generated
 *   temporarily in bin/, verifying high CR, fast throughput, and exact match.
 */
void tc08_large_repetitive_dataset_stress() {
    const string in_path = "bin/tmp_sys_tc08_large.log";
    const string arc_path = "bin/tmp_sys_tc08_large.ilcde";
    const string out_path = "bin/tmp_sys_tc08_out.log";

    string big;
    big.reserve(2600000);
    for (int i = 0; i < 40000; ++i) {
        string sec = (i % 60 < 10 ? "0" : "") + to_string(i % 60);
        int mod = i % 4;
        if (mod == 0) {
            big += "[10:01:" + sec + "] ERROR Connection timeout at server 192.168.1." +
                   to_string(10 + (i % 20)) + "\r\n";
        } else if (mod == 1) {
            big += "2026-12-20T22:45:12Z INFO User " + to_string(1000 + (i % 100)) +
                   " logged in from 10.0.0." + to_string(1 + (i % 15)) + "\r\n";
        } else if (mod == 2) {
            big += "[10:00:00] INFO Healthcheck OK on cluster primary node\r\n";
        } else {
            big += "WARN Retry attempt=" + to_string(1 + (i % 5)) +
                   " shard=" + to_string(1 + (i % 8)) + " host=172.16.0." +
                   to_string(1 + (i % 10)) + "\r\n";
        }
    }

    string err;
    CHECK(InputHandler::write_raw_bytes(in_path, big, err));

    CompressionStats cs;
    DecompressionStats ds;
    CHECK(CompressionEngine::compress_file_intelligent(in_path, arc_path, &cs, err));
    CHECK(cs.original_size > 2000000);
    CHECK(cs.total_entries == 40000);
    CHECK(cs.unique_templates == 4);
    CHECK(cs.compression_ratio > 30.0);

    CHECK(CompressionEngine::decompress_file(arc_path, out_path, &ds, err));
    bool equal = false;
    CHECK(CompressionEngine::verify_files_byte_equal(in_path, out_path, equal, err) && equal);

    cout << "    [INFO] TC-08 2.5MB Stress: Raw=" << cs.original_size
         << " B -> Archive=" << cs.archive_total_size
         << " B (" << cs.compression_ratio << "x, "
         << cs.space_saved_pct << "% saved, Comp="
         << cs.throughput_mb_s << " MB/s, Decomp="
         << ds.throughput_mb_s << " MB/s)\n";

    remove(in_path.c_str());
    remove(arc_path.c_str());
    remove(out_path.c_str());
}

/*
 * TC-09 (Boundary):
 *   Verify preservation of unusual characters, literal "{IP}"/"{TIME}",
 *   raw 0x1F sentinel bytes, embedded '\0', tabs, UTF-8, blank lines, and
 *   mixed CRLF/LF/CR/NONE line endings end-to-end.
 */
void tc09_unusual_chars_and_line_endings() {
    const string in_path = "bin/tmp_sys_tc09.log";
    const string arc_path = "bin/tmp_sys_tc09.ilcde";
    const string out_path = "bin/tmp_sys_tc09_out.log";

    string data;
    data += "literal {IP} {TIME} {UUID} {HEX} {ID}\r\n";
    data += "\r\n";
    data += "tab\tseparated\t\"quoted\"\tUTF8=\xC3\xA9\xE2\x9C\x93\n";
    data += "raw_sentinel=";
    data.push_back(SENTINEL_CHAR);
    data += " embedded_nul=";
    data.push_back('\0');
    data += " end\r";
    data += "no_newline_at_eof 192.168.1.50";

    string err;
    CHECK(InputHandler::write_raw_bytes(in_path, data, err));
    CHECK(CompressionEngine::compress_file_intelligent(in_path, arc_path, nullptr, err));
    CHECK(CompressionEngine::decompress_file(arc_path, out_path, nullptr, err));

    bool equal = false;
    CHECK(CompressionEngine::verify_files_byte_equal(in_path, out_path, equal, err) && equal);

    remove(in_path.c_str());
    remove(arc_path.c_str());
    remove(out_path.c_str());
}

/* ==================== GROUP 3: INVALID-INPUT SCENARIOS ==================== */

/*
 * TC-06 (Invalid-Input):
 *   Attempt to decompress corrupted archives (truncated header, bad magic,
 *   bad version, trailing bytes, Gate-1 payload flip, Gate-2 original CRC32
 *   tamper) and confirm non-zero error without creating corrupted output.
 */
void tc06_corrupted_archive_rejection() {
    const string in_path = "bin/tmp_sys_tc06_in.log";
    const string arc_path = "bin/tmp_sys_tc06_valid.ilcde";
    const string bad_arc = "bin/tmp_sys_tc06_bad.ilcde";
    const string bad_out = "bin/tmp_sys_tc06_must_not_exist.log";
    remove(bad_out.c_str());

    string err;
    CHECK(InputHandler::write_raw_bytes(in_path, "User 101 logged in from 192.168.1.5\n", err));
    CHECK(CompressionEngine::compress_file_intelligent(in_path, arc_path, nullptr, err));

    string valid;
    CHECK(InputHandler::read_raw_bytes(arc_path, valid, err));

    /* 1. Truncated header */
    CHECK(InputHandler::write_raw_bytes(bad_arc, valid.substr(0, 12), err));
    CHECK(!CompressionEngine::decompress_file(bad_arc, bad_out, nullptr, err));

    /* 2. Bad magic */
    string s = valid;
    s[0] = 'Z';
    CHECK(InputHandler::write_raw_bytes(bad_arc, s, err));
    CHECK(!CompressionEngine::decompress_file(bad_arc, bad_out, nullptr, err));

    /* 3. Unsupported version */
    s = valid;
    s[4] = 9;
    CHECK(InputHandler::write_raw_bytes(bad_arc, s, err));
    CHECK(!CompressionEngine::decompress_file(bad_arc, bad_out, nullptr, err));

    /* 4. Trailing garbage byte */
    s = valid;
    s.push_back('\xAA');
    CHECK(InputHandler::write_raw_bytes(bad_arc, s, err));
    CHECK(!CompressionEngine::decompress_file(bad_arc, bad_out, nullptr, err));

    /* 5. Gate-1 payload bit-flip via CLIApp */
    s = valid;
    s[ARCHIVE_HEADER_SIZE] = (char)(s[ARCHIVE_HEADER_SIZE] ^ 0x01);
    CHECK(InputHandler::write_raw_bytes(bad_arc, s, err));
    DynamicArray<string> cli_args;
    cli_args.push_back("ilcde");
    cli_args.push_back("decompress");
    cli_args.push_back(bad_arc);
    cli_args.push_back(bad_out);
    CHECK(call_cli(cli_args) != 0);

    /* 6. Gate-2 original_crc32 tamper */
    s = valid;
    s[40] = (char)(s[40] ^ 0xFF);
    CHECK(InputHandler::write_raw_bytes(bad_arc, s, err));
    CHECK(!CompressionEngine::decompress_file(bad_arc, bad_out, nullptr, err));

    /* Confirm corrupted output was never created */
    string probe;
    CHECK(!InputHandler::read_raw_bytes(bad_out, probe, err));

    remove(in_path.c_str());
    remove(arc_path.c_str());
    remove(bad_arc.c_str());
    remove(bad_out.c_str());
}

/*
 * Rubric (Invalid-Input):
 *   Verifies graceful error handling on missing files, unsupported extensions,
 *   inaccessible output folders, malformed CLI flags, and invalid interactive
 *   ConsoleMenu inputs (empty, non-numeric, out-of-range, inactive ID, EOF).
 */
void rubric_invalid_cli_and_menu_inputs() {
    string err;
    CHECK(!CompressionEngine::compress_file_intelligent("bin/no_file.log", "bin/x.ilcde", nullptr, err));
    CHECK(!CompressionEngine::compress_file_intelligent("datasets/file.csv", "bin/x.ilcde", nullptr, err));
    CHECK(!CompressionEngine::compress_file_intelligent("datasets/file.pdf", "bin/x.ilcde", nullptr, err));
    CHECK(!CompressionEngine::compress_file_intelligent("datasets/00_srs_example.log",
                                                        "bin/no_such_dir_xyz/out.ilcde",
                                                        nullptr,
                                                        err));

    /* CLI invalid command and bad flags */
    DynamicArray<string> bad1;
    bad1.push_back("ilcde");
    bad1.push_back("invalid_cmd");
    CHECK(call_cli(bad1) != 0);

    DynamicArray<string> bad2;
    bad2.push_back("ilcde");
    bad2.push_back("compress");
    bad2.push_back("datasets/00_srs_example.log");
    bad2.push_back("bin/tmp_sys_never.ilcde");
    bad2.push_back("--top");
    bad2.push_back("-5");
    CHECK(call_cli(bad2) != 0);

    DynamicArray<string> bad3;
    bad3.push_back("ilcde");
    bad3.push_back("compress");
    bad3.push_back("datasets/00_srs_example.log");
    bad3.push_back("bin/tmp_sys_never.ilcde");
    bad3.push_back("--top");
    bad3.push_back("xyz");
    CHECK(call_cli(bad3) != 0);

    DynamicArray<string> bad4;
    bad4.push_back("ilcde");
    bad4.push_back("stats");
    bad4.push_back("bin/missing_archive_999.ilcde");
    CHECK(call_cli(bad4) != 0);

    /* ConsoleMenu invalid inputs + EOF recovery */
    string bad_menu_script = "\nabc\n-9\n99\n6\n4\n3\n0\n";
    istringstream bad_in(bad_menu_script);
    ostringstream bad_out;
    CHECK(ConsoleMenu::run_interactive(bad_in, bad_out) == 0);
    string menu_text = bad_out.str();
    CHECK(menu_text.find("[Invalid input]") != string::npos);
    CHECK(menu_text.find("Dictionary is empty") != string::npos);
    CHECK(menu_text.find("[EOF reached") != string::npos);
}

}  // namespace

/*
 * Function: main
 *   Executes all 12 Phase 4.3 system tests organized into Normal, Boundary,
 *   and Invalid-Input groups, returning 0 only if every assertion passes.
 */
int main() {
    cout << "=== ILCDE Phase 4.3 System Test Suite (TC-01..TC-10) ===\n";
    bool all_ok = true;

    cout << "\n[GROUP 1: NORMAL SCENARIOS]\n";
    all_ok &= run_suite("TC-01 Repeated Entries Deduplicated", tc01_repeated_entries_deduplicated);
    all_ok &= run_suite("TC-02 Different Timestamps -> Shared Template", tc02_different_timestamps_common_template);
    all_ok &= run_suite("TC-03 Different IPs & Variables Preserved", tc03_different_ips_and_variables_preserved);
    all_ok &= run_suite("TC-05 Valid Archive Decompression (Byte-Exact)", tc05_decompress_valid_archives_byte_exact);
    all_ok &= run_suite("TC-10 Baseline vs Intelligent 4-Dataset Matrix", tc10_compare_baseline_vs_intelligent_matrix);
    all_ok &= run_suite("Rubric ConsoleMenu CRUD, Queue, Stack & MergeSort", rubric_console_menu_crud_and_traversal);

    cout << "\n[GROUP 2: BOUNDARY SCENARIOS]\n";
    all_ok &= run_suite("TC-04 No Repeated Patterns & 1-Byte File", tc04_unique_no_repeated_patterns);
    all_ok &= run_suite("TC-07 Empty 0-Byte File (Engine + CLI)", tc07_empty_zero_byte_file);
    all_ok &= run_suite("TC-08 Large Repetitive Stress (~2.5 MB, 40k Lines)", tc08_large_repetitive_dataset_stress);
    all_ok &= run_suite("TC-09 Unusual Chars, Sentinels & Mixed Endings", tc09_unusual_chars_and_line_endings);

    cout << "\n[GROUP 3: INVALID-INPUT SCENARIOS]\n";
    all_ok &= run_suite("TC-06 Corrupted Archive Rejection (Gate 1 & Gate 2)", tc06_corrupted_archive_rejection);
    all_ok &= run_suite("Rubric Invalid CLI Flags & Menu Input Recovery", rubric_invalid_cli_and_menu_inputs);

    cout << "\n--------------------------------------------------------\n"
         << "Total assertions: " << g_total_assertions
         << ", Failed: " << g_failed_assertions << '\n';
    return all_ok ? 0 : 1;
}
