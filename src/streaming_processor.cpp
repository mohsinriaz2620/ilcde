/*
 * File: src/streaming_processor.cpp
 * Purpose:
 *   Implements StreamingLogProcessor with chunked binary ifstream reads,
 *   cross-boundary line and CRLF handling, long-line truncation safety,
 *   bounded-memory duplicate detection, progress/cancellation callbacks,
 *   and stable merge_sort field sorting.
 *
 * Key Idea:
 *   A fixed-size read buffer (default 256 KB) feeds a single carry buffer
 *   holding the partial line at the end of each chunk. If a chunk ends on
 *   '\r', pending_cr waits for the first byte of the next chunk to decide
 *   whether it is CRLF or standalone CR. Thus chunk boundaries NEVER split
 *   a line or corrupt a line ending regardless of file size.
 *
 * Complexity Summary:
 *   - analyze_file: O(N) time, O(chunk_bytes + max_line_bytes + unique_keys) space
 *   - sort_records: O(R log R) time, O(R) space
 */

#include "core/streaming_processor.hpp"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

#include "ds/hash_table.hpp"
#include "ds/merge_sort.hpp"

using namespace std;
using namespace ilcde;

/*
 * Helper: SortableLogItem
 *   Wraps a LogRecord with pre-selected sort parameters so our simple
 *   single-parameter merge_sort<T> can sort stably by any field.
 */
struct SortableLogItem {
    LogRecord record;
    LogSortField field;
    bool descending;

    SortableLogItem() : record(), field(SORT_LINE_NUMBER), descending(false) {}

    SortableLogItem(const LogRecord& r, LogSortField f, bool desc)
        : record(r), field(f), descending(desc) {}

    bool operator<(const SortableLogItem& other) const {
        return LogRecord::compare_by(record, other.record, field, descending);
    }
};

/*
 * Helper: make_compact_dup_key
 *   Produces a compact fixed-size duplicate key (64-bit FNV-1a hex + length)
 *   for very large files so duplicate tracking stays bounded compared to
 *   keeping every full raw log line string inside the HashTable.
 */
static string make_compact_dup_key(const string& line) {
    uint64_t h = hash_string_fnv1a(line);
    char buf[40];
    snprintf(buf, sizeof(buf), "%016llx:%llu",
             (unsigned long long)h,
             (unsigned long long)line.size());
    return string(buf);
}

/*
 * Helper: process_one_line
 *   Parses a single complete line, handles multiline continuation merging,
 *   checks duplicate status, evaluates filters, updates running stats, and
 *   invokes optional collection/callback hooks.
 */
static void process_one_line(uint64_t line_number,
                             const string& line,
                             LineEnding ending,
                             bool was_truncated,
                             const LogParseConfig& parse_config,
                             const LogFilterCriteria& filter,
                             const StreamOptions& options,
                             HashTable& dup_table,
                             LogRecord& last_logical_record,
                             bool& has_last_logical,
                             LogAggregateStats& out_stats,
                             DynamicArray<LogRecord>* out_matched,
                             RecordCallback record_cb,
                             void* user_data) {
    if (was_truncated) {
        out_stats.truncated_line_count += 1;
    }

    LogRecord rec;
    LogParser::parse_line(line_number, line, ending, parse_config, rec);
    if (was_truncated) {
        rec.malformed = true;
    }

    bool is_dup = false;
    if (parse_config.detect_duplicates && !line.empty()) {
        string key = make_compact_dup_key(line);
        if (!dup_table.insert_or_assign(key, 1)) {
            is_dup = true;
        }
    }

    if (rec.is_multiline_continuation && parse_config.merge_multiline && has_last_logical) {
        if (last_logical_record.message.size() + rec.message.size() + 1 <= options.max_line_bytes) {
            last_logical_record.message += " | " + rec.message;
        }
    } else if (!rec.is_multiline_continuation) {
        last_logical_record = rec;
        has_last_logical = true;
    }

    const bool matched = filter.matches(rec, is_dup);
    out_stats.record_entry(rec, is_dup, matched);

    if (matched) {
        if (record_cb != nullptr) {
            record_cb(rec, is_dup, user_data);
        }
        if (out_matched != nullptr) {
            if (options.collect_limit == 0 || out_matched->size() < options.collect_limit) {
                out_matched->push_back(rec);
            }
        }
    }
}

/*
 * Method: StreamingLogProcessor::analyze_file
 *   Executes a single-pass buffered binary scan over input_path, handling
 *   chunk-spanning lines, split CRLF endings, progress callbacks, and
 *   graceful cancellation cleanly.
 */
bool StreamingLogProcessor::analyze_file(const string& input_path,
                                         const LogParseConfig& parse_config,
                                         const LogFilterCriteria& filter,
                                         const StreamOptions& options,
                                         LogAggregateStats& out_stats,
                                         string& out_error,
                                         DynamicArray<LogRecord>* out_matched,
                                         RecordCallback record_cb,
                                         ProgressCallback progress_cb,
                                         void* user_data) {
    out_stats.clear();
    out_error.clear();
    if (out_matched != nullptr) {
        out_matched->clear();
    }

    ifstream in(input_path.c_str(), ios::in | ios::binary);
    if (!in.is_open()) {
        out_error = "Cannot open log file for streaming: " + input_path;
        return false;
    }

    in.seekg(0, ios::end);
    streampos end_pos = in.tellg();
    if (end_pos < 0) {
        out_error = "Failed to determine file size: " + input_path;
        return false;
    }
    const uint64_t total_file_bytes = (uint64_t)end_pos;
    in.seekg(0, ios::beg);

    auto start_time = chrono::steady_clock::now();

    const size_t chunk_cap = (options.chunk_bytes > 0) ? options.chunk_bytes : (256 * 1024);
    const size_t line_cap = (options.max_line_bytes > 0) ? options.max_line_bytes : (1024 * 1024);
    const size_t batch_step = (options.batch_size > 0) ? options.batch_size : 4096;

    string chunk_buf;
    chunk_buf.resize(chunk_cap);

    string carry;
    bool carry_truncated = false;
    bool pending_cr = false;
    uint64_t bytes_read = 0;
    uint64_t line_number = 0;
    uint64_t lines_since_progress = 0;

    HashTable dup_table;
    LogRecord last_logical;
    bool has_last_logical = false;

    while (in) {
        in.read(&chunk_buf[0], (streamsize)chunk_cap);
        streamsize got = in.gcount();
        if (got <= 0) {
            break;
        }
        bytes_read += (uint64_t)got;

        size_t i = 0;
        const size_t n = (size_t)got;

        /* Resolve a '\r' that ended the previous chunk. */
        if (pending_cr) {
            pending_cr = false;
            LineEnding ending = LE_CR;
            if (chunk_buf[0] == '\n') {
                ending = LE_CRLF;
                i = 1;
            }
            line_number += 1;
            process_one_line(line_number, carry, ending, carry_truncated,
                             parse_config, filter, options, dup_table,
                             last_logical, has_last_logical, out_stats,
                             out_matched, record_cb, user_data);
            carry.clear();
            carry_truncated = false;
            lines_since_progress += 1;
        }

        size_t seg_start = i;
        while (i < n) {
            char ch = chunk_buf[i];
            if (ch == '\r') {
                /* Bulk-append the contiguous span before '\r'. */
                if (i > seg_start) {
                    size_t seg_len = i - seg_start;
                    if (carry.size() < line_cap) {
                        size_t avail = line_cap - carry.size();
                        size_t take = (seg_len < avail) ? seg_len : avail;
                        carry.append(chunk_buf.data() + seg_start, take);
                        if (take < seg_len) {
                            carry_truncated = true;
                        }
                    } else {
                        carry_truncated = true;
                    }
                }
                if (i + 1 < n) {
                    LineEnding ending = (chunk_buf[i + 1] == '\n') ? LE_CRLF : LE_CR;
                    i += (ending == LE_CRLF) ? 2 : 1;
                    line_number += 1;
                    process_one_line(line_number, carry, ending, carry_truncated,
                                     parse_config, filter, options, dup_table,
                                     last_logical, has_last_logical, out_stats,
                                     out_matched, record_cb, user_data);
                    carry.clear();
                    carry_truncated = false;
                    lines_since_progress += 1;
                } else {
                    pending_cr = true;
                    i += 1;
                }
                seg_start = i;
            } else if (ch == '\n') {
                /* Bulk-append the contiguous span before '\n'. */
                if (i > seg_start) {
                    size_t seg_len = i - seg_start;
                    if (carry.size() < line_cap) {
                        size_t avail = line_cap - carry.size();
                        size_t take = (seg_len < avail) ? seg_len : avail;
                        carry.append(chunk_buf.data() + seg_start, take);
                        if (take < seg_len) {
                            carry_truncated = true;
                        }
                    } else {
                        carry_truncated = true;
                    }
                }
                i += 1;
                line_number += 1;
                process_one_line(line_number, carry, LE_LF, carry_truncated,
                                 parse_config, filter, options, dup_table,
                                 last_logical, has_last_logical, out_stats,
                                 out_matched, record_cb, user_data);
                carry.clear();
                carry_truncated = false;
                lines_since_progress += 1;
                seg_start = i;
            } else {
                i += 1;
            }

            if (lines_since_progress >= batch_step) {
                lines_since_progress = 0;
                if (progress_cb != nullptr) {
                    if (!progress_cb(bytes_read, total_file_bytes, line_number, user_data)) {
                        out_stats.cancelled = true;
                        break;
                    }
                }
                if (options.print_progress && total_file_bytes > 0) {
                    double pct = 100.0 * (double)bytes_read / (double)total_file_bytes;
                    cout << "\r[Progress] " << line_number << " lines (" << (int)pct << "%)..." << flush;
                }
            }
        }

        /* Append trailing partial line bytes at end of chunk. */
        if (!out_stats.cancelled && n > seg_start) {
            size_t seg_len = n - seg_start;
            if (carry.size() < line_cap) {
                size_t avail = line_cap - carry.size();
                size_t take = (seg_len < avail) ? seg_len : avail;
                carry.append(chunk_buf.data() + seg_start, take);
                if (take < seg_len) {
                    carry_truncated = true;
                }
            } else {
                carry_truncated = true;
            }
        }

        if (out_stats.cancelled) {
            break;
        }
    }

    if (!out_stats.cancelled) {
        if (pending_cr) {
            line_number += 1;
            process_one_line(line_number, carry, LE_CR, carry_truncated,
                             parse_config, filter, options, dup_table,
                             last_logical, has_last_logical, out_stats,
                             out_matched, record_cb, user_data);
            carry.clear();
        } else if (!carry.empty()) {
            line_number += 1;
            process_one_line(line_number, carry, LE_NONE, carry_truncated,
                             parse_config, filter, options, dup_table,
                             last_logical, has_last_logical, out_stats,
                             out_matched, record_cb, user_data);
            carry.clear();
        }
    }

    if (options.print_progress && total_file_bytes > 0) {
        cout << "\r[Progress] " << line_number << " lines (100%)    \n";
    }
    if (progress_cb != nullptr && !out_stats.cancelled) {
        progress_cb(bytes_read, total_file_bytes, line_number, user_data);
    }

    out_stats.total_bytes = bytes_read;
    auto end_time = chrono::steady_clock::now();
    double elapsed_ms = chrono::duration<double, milli>(end_time - start_time).count();
    out_stats.finalize(elapsed_ms);

    return true;
}

/*
 * Method: StreamingLogProcessor::sort_records
 *   Wraps records in SortableLogItem, sorts stably via merge_sort<T>, and
 *   copies the ordered LogRecords back out.
 */
void StreamingLogProcessor::sort_records(DynamicArray<LogRecord>& records,
                                         LogSortField field,
                                         bool descending) {
    if (records.size() <= 1 || field == SORT_NONE) {
        return;
    }

    DynamicArray<SortableLogItem> items;
    items.reserve(records.size());
    for (size_t i = 0; i < records.size(); ++i) {
        items.push_back(SortableLogItem(records[i], field, descending));
    }

    merge_sort(items);

    for (size_t i = 0; i < items.size(); ++i) {
        records[i] = items[i].record;
    }
}
