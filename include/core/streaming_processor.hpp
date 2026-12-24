/*
 * File: include/core/streaming_processor.hpp
 * Purpose:
 *   Declares StreamingLogProcessor for bounded-memory, single-execution
 *   processing of arbitrarily large log files (10k, 100k, 1M+ lines) with
 *   buffered I/O, internal batching, multiline handling, filtering,
 *   progress reporting, cancellation, and stable field-based sorting.
 *
 * Key Idea:
 *   Reads raw bytes in fixed-size chunks (default 256 KB) using buffered
 *   binary ifstream I/O and emits complete lines while carrying partial
 *   lines and split CRLF pairs cleanly across chunk boundaries. Statistics
 *   are updated in O(1) memory per record so files far larger than 10,000
 *   lines or available RAM are processed in a single user-initiated pass.
 *
 * Complexity Summary:
 *   - analyze_file: O(N) time, O(chunk_bytes + max_line_bytes + unique_dups) space
 *   - sort_records: O(R log R) time, O(R) space (R = matched records)
 */

#ifndef ILCDE_CORE_STREAMING_PROCESSOR_HPP
#define ILCDE_CORE_STREAMING_PROCESSOR_HPP

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>

#include "core/log_record.hpp"
#include "ds/dynamic_array.hpp"

namespace ilcde {

using namespace std;

/*
 * Struct: StreamOptions
 *   Configures buffered I/O chunk size, internal batching, long-line safety,
 *   and optional collection limit when retaining matched records.
 */
struct StreamOptions {
    size_t chunk_bytes;
    size_t batch_size;
    size_t max_line_bytes;
    size_t collect_limit;
    bool print_progress;

    /* Default constructor: 256 KB read chunks, 4,096-line batches, 1 MB line cap. */
    StreamOptions()
        : chunk_bytes(256 * 1024),
          batch_size(4096),
          max_line_bytes(1024 * 1024),
          collect_limit(0),
          print_progress(false) {}
};

/*
 * Plain function-pointer callbacks (no templates / std::function overhead):
 *   - ProgressCallback returns false to request clean cancellation.
 *   - RecordCallback receives each matched LogRecord and its duplicate flag.
 */
typedef bool (*ProgressCallback)(uint64_t bytes_read,
                                 uint64_t total_bytes,
                                 uint64_t lines_processed,
                                 void* user_data);

typedef void (*RecordCallback)(const LogRecord& record,
                               bool is_duplicate,
                               void* user_data);

/*
 * Class: StreamingLogProcessor
 *   Concrete streaming engine processing arbitrarily large log files in a
 *   single execution with bounded memory and full record integrity.
 */
class StreamingLogProcessor {
public:
    /*
     * Method: analyze_file
     *   Streams input_path in fixed-size binary chunks, parses every line
     *   with LogParser, merges multiline continuations when configured,
     *   tracks exact duplicates (via HashTable), evaluates filter criteria,
     *   updates out_stats in O(1) memory, and invokes optional callbacks.
     *   Returns false on I/O errors (sets out_error); cancellation sets
     *   out_stats.cancelled = true and returns true.
     */
    static bool analyze_file(const string& input_path,
                             const LogParseConfig& parse_config,
                             const LogFilterCriteria& filter,
                             const StreamOptions& options,
                             LogAggregateStats& out_stats,
                             string& out_error,
                             DynamicArray<LogRecord>* out_matched = nullptr,
                             RecordCallback record_cb = nullptr,
                             ProgressCallback progress_cb = nullptr,
                             void* user_data = nullptr);

    /*
     * Method: sort_records
     *   Sorts collected LogRecord objects stably by the requested field
     *   (line number, timestamp, severity, or source) using merge_sort.
     */
    static void sort_records(DynamicArray<LogRecord>& records,
                             LogSortField field,
                             bool descending);
};

}  // namespace ilcde

#endif  // ILCDE_CORE_STREAMING_PROCESSOR_HPP
