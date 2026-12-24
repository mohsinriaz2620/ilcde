/*
 * File: include/core/log_record.hpp
 * Purpose:
 *   Declares structured log record types, severity levels, format tags,
 *   configurable parsing rules, filtering criteria, aggregate statistics,
 *   and the concrete LogParser utility for real-world log processing.
 *
 * Key Idea:
 *   Decouples structured log parsing, validation, and analytics from the
 *   compression/deduplication pipeline and from any CLI/GUI layer. Supports
 *   multiple common log formats (Bracketed, ISO-8601, Syslog, Apache CLF,
 *   Key-Value, JSON Lines, and Plain Text) using fast deterministic scans
 *   with zero std::regex overhead and graceful handling of malformed lines.
 *
 * Complexity Summary:
 *   - parse_line:        O(L) time, O(L) space (L = line length in bytes)
 *   - matches_filter:    O(L) worst-case substring check, O(1) extra space
 *   - record_stats:      O(1) per record
 */

#ifndef ILCDE_CORE_LOG_RECORD_HPP
#define ILCDE_CORE_LOG_RECORD_HPP

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>

#include "core/types.hpp"

namespace ilcde {

using namespace std;

/*
 * Enum: LogSeverity
 *   Ordered severity levels from least to most critical so range filtering
 *   (record.severity >= min_severity) is a single integer comparison.
 */
enum LogSeverity {
    SEV_UNKNOWN = 0,
    SEV_TRACE = 1,
    SEV_DEBUG = 2,
    SEV_INFO = 3,
    SEV_WARN = 4,
    SEV_ERROR = 5,
    SEV_FATAL = 6
};

const size_t LOG_SEVERITY_COUNT = 7;

/*
 * Enum: LogFormat
 *   Supported input log formats. FMT_AUTO inspects each line to pick the
 *   best matching parser automatically.
 */
enum LogFormat {
    FMT_AUTO = 0,
    FMT_BRACKETED = 1,
    FMT_ISO_PLAIN = 2,
    FMT_SYSLOG = 3,
    FMT_APACHE_CLF = 4,
    FMT_KEY_VALUE = 5,
    FMT_JSON_LINES = 6,
    FMT_PLAIN = 7
};

/*
 * Enum: LogSortField
 *   Fields supported when sorting structured log records.
 */
enum LogSortField {
    SORT_NONE = 0,
    SORT_LINE_NUMBER = 1,
    SORT_TIMESTAMP = 2,
    SORT_SEVERITY = 3,
    SORT_SOURCE = 4
};

/* Returns a short uppercase label for a LogSeverity value. */
string severity_to_string(LogSeverity sev);

/* Parses common severity tokens (INFO, WARN, WARNING, ERROR, ERR, CRIT, FATAL, etc.). */
LogSeverity parse_severity_token(const string& token);

/* Returns a readable label for a LogFormat value. */
string format_to_string(LogFormat fmt);

/* Parses a format name ("auto", "bracketed", "iso", "syslog", "clf", "kv", "json", "plain"). */
bool parse_format_name(const string& name, LogFormat& out_format);

/*
 * Struct: LogRecord
 *   Structured representation of one parsed log entry, preserving line
 *   number, line ending, validation flags, and optional raw content.
 */
struct LogRecord {
    uint64_t line_number;
    string timestamp;
    LogSeverity severity;
    string source;
    string message;
    string raw_line;
    LineEnding ending;
    LogFormat detected_format;
    bool malformed;
    bool missing_fields;
    bool is_multiline_continuation;

    /* Default constructor: initializes an empty unknown-severity record. */
    LogRecord();

    /* Comparison helper used for stable sorting across common fields. */
    static bool compare_by(const LogRecord& a,
                           const LogRecord& b,
                           LogSortField field,
                           bool descending);

    /* Prints a compact one-line representation via cout. */
    void print_compact() const;
};

/*
 * Struct: LogParseConfig
 *   Configurable parsing behavior for LogParser and StreamingLogProcessor.
 */
struct LogParseConfig {
    LogFormat format;
    bool merge_multiline;
    bool detect_duplicates;
    bool keep_raw_lines;
    size_t max_line_bytes;

    /* Default constructor: enables auto-format, multiline merging, and dedup counting. */
    LogParseConfig();
};

/*
 * Struct: LogFilterCriteria
 *   Filter predicates evaluated against each parsed LogRecord.
 */
struct LogFilterCriteria {
    LogSeverity min_severity;
    string substring_query;
    string source_filter;
    string start_timestamp;
    string end_timestamp;
    bool only_malformed;
    bool only_duplicates;

    /* Default constructor: matches all records. */
    LogFilterCriteria();

    /* Returns true if any filter predicate is active. */
    bool has_active_filter() const;

    /* Returns true if record satisfies every active filter criterion. */
    bool matches(const LogRecord& record, bool is_duplicate) const;
};

/*
 * Struct: LogAggregateStats
 *   Running summary statistics computed in O(1) memory per record during
 *   streaming or batch log processing.
 */
struct LogAggregateStats {
    uint64_t total_lines;
    uint64_t total_records;
    uint64_t matched_records;
    uint64_t total_bytes;
    uint64_t malformed_count;
    uint64_t missing_field_count;
    uint64_t multiline_continuation_count;
    uint64_t duplicate_count;
    uint64_t truncated_line_count;
    uint64_t severity_counts[LOG_SEVERITY_COUNT];
    uint64_t format_counts[8];
    string min_timestamp;
    string max_timestamp;
    double elapsed_ms;
    double throughput_mb_s;
    bool cancelled;

    /* Default constructor: zeroes all counters. */
    LogAggregateStats();

    /* Resets all counters and timestamps. */
    void clear();

    /* Updates running counters with one parsed record. */
    void record_entry(const LogRecord& record, bool is_duplicate, bool matched_filter);

    /* Computes derived throughput from total_bytes and elapsed_ms. */
    void finalize(double duration_ms);

    /* Prints a readable summary report via cout. */
    void print_summary() const;
};

/*
 * Class: LogParser
 *   Concrete multi-format parser (no templates) converting raw log lines
 *   into structured LogRecord instances with graceful malformed handling.
 */
class LogParser {
public:
    /*
     * Method: is_multiline_continuation
     *   Detects common continuation lines such as indented stack-trace
     *   frames, "at ", "Caused by:", or Python "Traceback" / "File " lines.
     */
    static bool is_multiline_continuation(const string& line);

    /*
     * Method: parse_line
     *   Parses raw_line according to config. Never throws on malformed or
     *   truncated input; instead sets malformed / missing_fields flags.
     */
    static void parse_line(uint64_t line_number,
                           const string& raw_line,
                           LineEnding ending,
                           const LogParseConfig& config,
                           LogRecord& out_record);
};

}  // namespace ilcde

#endif  // ILCDE_CORE_LOG_RECORD_HPP
