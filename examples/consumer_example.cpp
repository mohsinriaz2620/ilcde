/*
 * File: examples/consumer_example.cpp
 * Purpose:
 *   Minimal standalone example showing how an external C++17 application
 *   consumes the installed ILCDE library via #include <ilcde/ilcde.hpp>.
 */

#include <cstdio>
#include <iostream>
#include <string>

#include <ilcde/ilcde.hpp>

using namespace std;
using namespace ilcde;

int main() {
    cout << "ILCDE Library Consumer Example (v" << get_version_string() << ")\n";

    const string sample_log = "ilcde_example_sample.log";
    const string sample_arc = "ilcde_example_sample.ilcde";
    string err;

    string content;
    content += "2026-12-25T10:00:00Z INFO Service started\n";
    content += "2026-12-25T10:00:01Z WARN Cache miss on shard 3\n";
    content += "2026-12-25T10:00:02Z ERROR Database timeout at 192.168.1.10\n";
    content += "2026-12-25T10:00:02Z ERROR Database timeout at 192.168.1.10\n";

    if (!InputHandler::write_raw_bytes(sample_log, content, err)) {
        cerr << "Write failed: " << err << "\n";
        return 1;
    }

    LogParseConfig parse_cfg;
    LogFilterCriteria filter;
    filter.min_severity = SEV_WARN;
    StreamOptions opts;
    LogAggregateStats stats;
    DynamicArray<LogRecord> matched;

    if (!StreamingLogProcessor::analyze_file(sample_log, parse_cfg, filter, opts,
                                             stats, err, &matched)) {
        cerr << "Analyze failed: " << err << "\n";
        remove(sample_log.c_str());
        return 1;
    }

    cout << "Matched WARN+ records: " << matched.size()
         << " (duplicates: " << stats.duplicate_count << ")\n";

    CompressionStats cs;
    if (CompressionEngine::compress_file_intelligent(sample_log, sample_arc, &cs, err)) {
        cout << "Compressed " << cs.original_size << " B -> "
             << cs.archive_total_size << " B (" << cs.compression_ratio << "x)\n";
    }

    remove(sample_log.c_str());
    remove(sample_arc.c_str());
    return 0;
}
