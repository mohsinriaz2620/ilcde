/*
 * File: tests/bench_algorithms.cpp
 * Purpose:
 *   Reproducible benchmark suite measuring:
 *     1. Sorting algorithms on 50,000 log severity/frequency keys:
 *        - custom merge_sort<T> (stable, O(N log N))
 *        - std::sort (Introsort, unstable, O(N log N))
 *        - std::stable_sort (Merge-based, stable, O(N log N))
 *        - Counting Sort (specialized stable O(N + K) for 7 severity levels)
 *     2. StreamingLogProcessor scale benchmarks across:
 *        1,000 | 9,999 | 10,000 | 10,001 | 50,000 | 100,000 | 1,000,000 lines
 *        in a single user-initiated execution with bounded memory.
 *
 * Usage:
 *   .\bin\bench_algorithms.exe
 */

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include "core/log_record.hpp"
#include "core/streaming_processor.hpp"
#include "ds/dynamic_array.hpp"
#include "ds/merge_sort.hpp"

using namespace std;
using namespace ilcde;

namespace {

struct SevKeyItem {
    int severity;
    int orig_index;

    SevKeyItem() : severity(0), orig_index(0) {}
    SevKeyItem(int s, int idx) : severity(s), orig_index(idx) {}

    bool operator<(const SevKeyItem& other) const {
        return severity < other.severity;
    }
};

/* Deterministic LCG generator so benchmarks are 100% reproducible. */
uint32_t next_lcg(uint32_t& state) {
    state = state * 1664525U + 1013904223U;
    return state;
}

void run_sorting_benchmark(size_t count) {
    cout << "\n=== Sorting Algorithm Benchmark (N = " << count << ", 3 repetitions) ===\n";
    uint32_t seed = 42U;
    vector<SevKeyItem> base(count);
    for (size_t i = 0; i < count; ++i) {
        base[i] = SevKeyItem((int)(next_lcg(seed) % 7U), (int)i);
    }

    double merge_total = 0.0;
    double std_sort_total = 0.0;
    double std_stable_total = 0.0;
    double counting_total = 0.0;

    for (int rep = 0; rep < 3; ++rep) {
        /* 1. Custom merge_sort<T> */
        DynamicArray<SevKeyItem> da;
        da.reserve(count);
        for (size_t i = 0; i < count; ++i) da.push_back(base[i]);
        auto t0 = chrono::steady_clock::now();
        merge_sort(da);
        auto t1 = chrono::steady_clock::now();
        merge_total += chrono::duration<double, milli>(t1 - t0).count();

        /* 2. std::sort (Introsort) */
        vector<SevKeyItem> v1 = base;
        t0 = chrono::steady_clock::now();
        sort(v1.begin(), v1.end());
        t1 = chrono::steady_clock::now();
        std_sort_total += chrono::duration<double, milli>(t1 - t0).count();

        /* 3. std::stable_sort */
        vector<SevKeyItem> v2 = base;
        t0 = chrono::steady_clock::now();
        stable_sort(v2.begin(), v2.end());
        t1 = chrono::steady_clock::now();
        std_stable_total += chrono::duration<double, milli>(t1 - t0).count();

        /* 4. Counting Sort (K = 7 severity buckets, stable) */
        vector<SevKeyItem> v3(count);
        t0 = chrono::steady_clock::now();
        size_t counts[7] = {0, 0, 0, 0, 0, 0, 0};
        for (size_t i = 0; i < count; ++i) counts[base[i].severity] += 1;
        size_t offsets[7] = {0, 0, 0, 0, 0, 0, 0};
        for (int k = 1; k < 7; ++k) offsets[k] = offsets[k - 1] + counts[k - 1];
        for (size_t i = 0; i < count; ++i) {
            v3[offsets[base[i].severity]++] = base[i];
        }
        t1 = chrono::steady_clock::now();
        counting_total += chrono::duration<double, milli>(t1 - t0).count();
    }

    cout << fixed << setprecision(3)
         << "  merge_sort<T> (custom stable):   " << (merge_total / 3.0) << " ms avg\n"
         << "  std::sort (Introsort, unstable): " << (std_sort_total / 3.0) << " ms avg\n"
         << "  std::stable_sort (merge-based):  " << (std_stable_total / 3.0) << " ms avg\n"
         << "  Counting Sort (K=7, stable):     " << (counting_total / 3.0) << " ms avg\n";
}

bool generate_log_file(const string& path, size_t line_count) {
    ofstream out(path.c_str(), ios::out | ios::binary | ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    const char* levels[5] = {"INFO", "DEBUG", "WARN", "ERROR", "FATAL"};
    char buf[192];
    for (size_t i = 0; i < line_count; ++i) {
        int len = snprintf(buf, sizeof(buf),
                           "2026-12-25T%02u:%02u:%02uZ %s Request id=%u from 192.168.1.%u status=%u\n",
                           (unsigned)((i / 3600) % 24),
                           (unsigned)((i / 60) % 60),
                           (unsigned)(i % 60),
                           levels[i % 5],
                           (unsigned)(1000 + (i % 500)),
                           (unsigned)(1 + (i % 250)),
                           (unsigned)((i % 5 == 3) ? 500 : 200));
        if (len > 0) {
            out.write(buf, (streamsize)len);
        }
    }
    out.flush();
    return (bool)out;
}

void run_streaming_scale_benchmark() {
    cout << "\n=== Streaming Scale Benchmark (Single Execution, 256 KB Chunks) ===\n";
    cout << "  Lines       Bytes        Time (ms)   Throughput (MB/s)  Errors  ExactDup\n";

    const size_t sizes[7] = {1000, 9999, 10000, 10001, 50000, 100000, 1000000};
    const string tmp_path = "bin/tmp_bench_scale.log";

    LogParseConfig cfg;
    cfg.format = FMT_ISO_PLAIN;
    cfg.detect_duplicates = false; /* Keep RAM strictly O(1) on 1M-line run. */
    LogFilterCriteria filter;
    StreamOptions opts;
    opts.chunk_bytes = 256 * 1024;

    for (size_t s = 0; s < 7; ++s) {
        size_t n = sizes[s];
        if (!generate_log_file(tmp_path, n)) {
            cerr << "Failed to generate benchmark file for " << n << " lines.\n";
            return;
        }
        LogAggregateStats stats;
        string err;
        bool ok = StreamingLogProcessor::analyze_file(tmp_path, cfg, filter, opts, stats, err);
        if (!ok || stats.total_lines != (uint64_t)n) {
            cerr << "Benchmark failed for " << n << " lines: " << err
                 << " (got " << stats.total_lines << ")\n";
            remove(tmp_path.c_str());
            return;
        }

        cout << "  " << setw(9) << stats.total_lines
             << "   " << setw(10) << stats.total_bytes
             << "   " << setw(9) << fixed << setprecision(3) << stats.elapsed_ms
             << "   " << setw(16) << fixed << setprecision(2) << stats.throughput_mb_s
             << "   " << setw(6) << stats.severity_counts[SEV_ERROR]
             << "  " << setw(8) << stats.duplicate_count << "\n";
        remove(tmp_path.c_str());
    }
}

}  // namespace

int main() {
    cout << "=== ILCDE v2.0.0 Algorithm & Scale Benchmark Suite ===\n";
#if defined(__clang__)
    cout << "Compiler: Clang " << __clang_version__ << " (C++17, -O3)\n";
#elif defined(_MSC_VER)
    cout << "Compiler: MSVC " << _MSC_VER << " (C++17, -O3)\n";
#elif defined(__GNUC__)
    cout << "Compiler: GCC " << __VERSION__ << " (C++17, -O3)\n";
#else
    cout << "Compiler: unknown (C++17, -O3)\n";
#endif
    run_sorting_benchmark(50000);
    run_streaming_scale_benchmark();
    return 0;
}
