/*
 * File: tests/test_streaming.cpp
 * Purpose:
 *   Comprehensive automated unit & integration tests for LogParser and
 *   StreamingLogProcessor covering all boundary conditions, formats,
 *   malformed/missing fields, multiline entries, tiny chunk boundaries,
 *   long lines, cancellation, sorting, and >10,000-line single execution.
 *
 * Note:
 *   Uses concrete TestFunc function pointers (zero templates) per AGENTS.md.
 */

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

#include "core/input_handler.hpp"
#include "core/log_record.hpp"
#include "core/streaming_processor.hpp"
#include "ds/dynamic_array.hpp"

using namespace std;
using namespace ilcde;

namespace {

int g_total = 0;
int g_failed = 0;

void check(bool cond, const char* expr, int line) {
    ++g_total;
    if (!cond) {
        ++g_failed;
        cerr << "  [FAIL] line " << line << ": " << expr << "\n";
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

typedef void (*TestFunc)();

bool run_suite(const char* name, TestFunc fn) {
    int before_t = g_total;
    int before_f = g_failed;
    fn();
    int ran = g_total - before_t;
    int fail = g_failed - before_f;
    cout << (fail == 0 ? "[PASS] " : "[FAIL] ") << name
         << " (" << (ran - fail) << "/" << ran << " assertions)\n";
    return fail == 0;
}

bool cancel_after_ten_lines(uint64_t /*bytes_read*/,
                            uint64_t /*total_bytes*/,
                            uint64_t lines_processed,
                            void* user_data) {
    uint64_t* calls = (uint64_t*)user_data;
    *calls += 1;
    return lines_processed < 10;
}

/* 1. Empty and single-line files */
void test_empty_and_single_line() {
    const string path = "bin/tmp_stream_empty.log";
    string err;
    LogParseConfig cfg;
    LogFilterCriteria flt;
    StreamOptions opts;
    LogAggregateStats stats;

    CHECK(InputHandler::write_raw_bytes(path, "", err));
    CHECK(StreamingLogProcessor::analyze_file(path, cfg, flt, opts, stats, err));
    CHECK(stats.total_lines == 0);
    CHECK(stats.total_bytes == 0);
    CHECK(stats.malformed_count == 0);

    CHECK(InputHandler::write_raw_bytes(path, "[10:00:00] INFO single line no nl", err));
    CHECK(StreamingLogProcessor::analyze_file(path, cfg, flt, opts, stats, err));
    CHECK(stats.total_lines == 1);
    CHECK(stats.severity_counts[SEV_INFO] == 1);

    CHECK(InputHandler::write_raw_bytes(path, "[10:00:00] ERROR with crlf\r\n", err));
    CHECK(StreamingLogProcessor::analyze_file(path, cfg, flt, opts, stats, err));
    CHECK(stats.total_lines == 1);
    CHECK(stats.severity_counts[SEV_ERROR] == 1);

    remove(path.c_str());
}

/* 2. Multi-format parsing, malformed records, missing fields, multiline */
void test_formats_malformed_and_multiline() {
    const string path = "bin/tmp_stream_formats.log";
    string data;
    data += "[10:01:00] INFO Bracketed message\n";
    data += "2026-12-25T10:02:00Z WARN Disk almost full\n";
    data += "Dec 25 10:03:00 host1 sshd: Connection error from 10.0.0.5\n";
    data += "ts=2026-12-25T10:04:00Z level=DEBUG source=auth msg=\"Token refreshed\"\n";
    data += "{\"timestamp\":\"2026-12-25T10:05:00Z\",\"level\":\"FATAL\",\"source\":\"db\",\"message\":\"Crash\"}\n";
    data += "{\"timestamp\":\"broken json without closing brace\n";
    data += "    at com.example.Service.run(Service.java:42)\n";
    data += "Caused by: NullPointerException\n";
    data += "plain line without severity or timestamp\n";

    string err;
    CHECK(InputHandler::write_raw_bytes(path, data, err));

    LogParseConfig cfg;
    cfg.format = FMT_AUTO;
    LogFilterCriteria flt;
    StreamOptions opts;
    LogAggregateStats stats;
    DynamicArray<LogRecord> records;

    CHECK(StreamingLogProcessor::analyze_file(path, cfg, flt, opts, stats, err, &records));
    CHECK(stats.total_lines == 9);
    CHECK(stats.multiline_continuation_count == 2);
    CHECK(stats.total_records == 7);
    CHECK(stats.malformed_count == 1);
    CHECK(stats.missing_field_count >= 1);
    CHECK(stats.severity_counts[SEV_INFO] == 1);
    CHECK(stats.severity_counts[SEV_WARN] == 1);
    CHECK(stats.severity_counts[SEV_ERROR] == 1);
    CHECK(stats.severity_counts[SEV_DEBUG] == 1);
    CHECK(stats.severity_counts[SEV_FATAL] == 1);
    CHECK(records[4].detected_format == FMT_JSON_LINES);
    CHECK(records[4].source == "db");
    CHECK(records[5].malformed == true);

    remove(path.c_str());
}

/* 3. Exact 9,999 / 10,000 / 10,001 / 50,000 line single-execution boundary test */
void test_boundary_line_counts_and_duplicates() {
    const string path = "bin/tmp_stream_counts.log";
    const size_t counts[4] = {9999, 10000, 10001, 50000};
    LogParseConfig cfg;
    cfg.format = FMT_ISO_PLAIN;
    cfg.detect_duplicates = true;
    LogFilterCriteria flt;
    StreamOptions opts;
    opts.chunk_bytes = 64 * 1024;

    for (size_t c = 0; c < 4; ++c) {
        size_t n = counts[c];
        {
            ofstream out(path.c_str(), ios::out | ios::binary | ios::trunc);
            for (size_t i = 0; i < n; ++i) {
                if (i % 2 == 0) {
                    out << "2026-12-25T10:00:00Z INFO Repeated heartbeat line\n";
                } else {
                    out << "2026-12-25T10:00:01Z ERROR Unique event " << i << "\n";
                }
            }
        }
        LogAggregateStats stats;
        string err;
        CHECK(StreamingLogProcessor::analyze_file(path, cfg, flt, opts, stats, err));
        CHECK(stats.total_lines == (uint64_t)n);
        size_t expected_heartbeats = (n + 1) / 2;
        CHECK(stats.duplicate_count == (uint64_t)(expected_heartbeats - 1));
        CHECK(stats.severity_counts[SEV_ERROR] == (uint64_t)(n / 2));
        remove(path.c_str());
    }
}

/* 4. Tiny chunk size (7 bytes) verifying split CRLF and line integrity */
void test_tiny_chunk_boundary_integrity() {
    const string path = "bin/tmp_stream_chunk7.log";
    string data;
    for (int i = 0; i < 200; ++i) {
        data += "[10:00:00] INFO line_" + to_string(i) + "\r\n";
    }
    data += "[10:00:01] WARN final_without_eol";

    string err;
    CHECK(InputHandler::write_raw_bytes(path, data, err));

    LogParseConfig cfg;
    LogFilterCriteria flt;
    StreamOptions opts;
    opts.chunk_bytes = 7; /* Forces CRLF and lines to split constantly across chunks. */
    LogAggregateStats stats;
    DynamicArray<LogRecord> recs;

    CHECK(StreamingLogProcessor::analyze_file(path, cfg, flt, opts, stats, err, &recs));
    CHECK(stats.total_lines == 201);
    CHECK(recs.size() == 201);
    CHECK(recs[0].message == "line_0");
    CHECK(recs[199].message == "line_199");
    CHECK(recs[200].message == "final_without_eol");
    CHECK(recs[200].ending == LE_NONE);

    remove(path.c_str());
}

/* 5. Unsorted timestamps + filtering + stable sorting */
void test_filtering_and_stable_sorting() {
    const string path = "bin/tmp_stream_sort.log";
    string data;
    data += "2026-12-25T12:00:00Z INFO c\n";
    data += "2026-12-25T08:00:00Z ERROR a\n";
    data += "2026-12-25T10:00:00Z WARN b\n";
    data += "2026-12-25T08:00:00Z FATAL d\n";

    string err;
    CHECK(InputHandler::write_raw_bytes(path, data, err));

    LogParseConfig cfg;
    LogFilterCriteria flt;
    flt.min_severity = SEV_WARN;
    StreamOptions opts;
    LogAggregateStats stats;
    DynamicArray<LogRecord> recs;

    CHECK(StreamingLogProcessor::analyze_file(path, cfg, flt, opts, stats, err, &recs));
    CHECK(recs.size() == 3);

    StreamingLogProcessor::sort_records(recs, SORT_TIMESTAMP, false);
    CHECK(recs[0].line_number == 2); /* Stability: 08:00 line 2 before line 4 */
    CHECK(recs[1].line_number == 4);
    CHECK(recs[2].line_number == 3);

    StreamingLogProcessor::sort_records(recs, SORT_SEVERITY, true);
    CHECK(recs[0].severity == SEV_FATAL);
    CHECK(recs[1].severity == SEV_ERROR);
    CHECK(recs[2].severity == SEV_WARN);

    remove(path.c_str());
}

/* 6. Very long line truncation safety, invalid path, and cancellation */
void test_long_line_invalid_path_and_cancel() {
    const string path = "bin/tmp_stream_long.log";
    string long_line = "[10:00:00] INFO " + string(500, 'X') + "\n";
    string err;
    CHECK(InputHandler::write_raw_bytes(path, long_line, err));

    LogParseConfig cfg;
    LogFilterCriteria flt;
    StreamOptions opts;
    opts.max_line_bytes = 64;
    LogAggregateStats stats;
    CHECK(StreamingLogProcessor::analyze_file(path, cfg, flt, opts, stats, err));
    CHECK(stats.total_lines == 1);
    CHECK(stats.truncated_line_count == 1);
    CHECK(stats.malformed_count == 1);
    remove(path.c_str());

    /* Invalid path */
    CHECK(!StreamingLogProcessor::analyze_file("bin/does_not_exist_xyz.log", cfg, flt, opts, stats, err));
    CHECK(!err.empty());

    /* Cancellation */
    const string cancel_path = "bin/tmp_stream_cancel.log";
    string many;
    for (int i = 0; i < 100; ++i) {
        many += "[10:00:00] INFO row " + to_string(i) + "\n";
    }
    CHECK(InputHandler::write_raw_bytes(cancel_path, many, err));
    opts = StreamOptions();
    opts.batch_size = 5;
    uint64_t cb_calls = 0;
    CHECK(StreamingLogProcessor::analyze_file(cancel_path, cfg, flt, opts, stats, err,
                                              nullptr, nullptr, cancel_after_ten_lines, &cb_calls));
    CHECK(stats.cancelled == true);
    CHECK(stats.total_lines < 100);
    CHECK(cb_calls >= 1);
    remove(cancel_path.c_str());
}

}  // namespace

int main() {
    cout << "=== ILCDE v2.0.0 Streaming & LogParser Test Suite ===\n";
    bool ok = true;
    ok &= run_suite("Empty & Single-Line Files", test_empty_and_single_line);
    ok &= run_suite("Multi-Format, Malformed, Missing Fields & Multiline", test_formats_malformed_and_multiline);
    ok &= run_suite("Boundary Counts (9999/10000/10001/50000) & Duplicates", test_boundary_line_counts_and_duplicates);
    ok &= run_suite("Tiny 7-Byte Chunk Boundary & Split CRLF Integrity", test_tiny_chunk_boundary_integrity);
    ok &= run_suite("Filtering & Stable Field Sorting", test_filtering_and_stable_sorting);
    ok &= run_suite("Long-Line Truncation, Invalid Path & Cancellation", test_long_line_invalid_path_and_cancel);
    cout << "------------------------------------------------------\n"
         << "Total assertions: " << g_total << ", Failed: " << g_failed << "\n";
    return ok ? 0 : 1;
}
