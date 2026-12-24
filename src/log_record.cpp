/*
 * File: src/log_record.cpp
 * Purpose:
 *   Implements structured log parsing, severity classification, format
 *   detection, record filtering, field-based comparison, and streaming
 *   aggregate statistics for ILCDE.
 *
 * Key Idea:
 *   Uses deterministic character-by-character scanners (zero std::regex)
 *   for Bracketed, ISO-8601, Syslog, Apache CLF, Key-Value, and JSON Lines
 *   formats. Malformed lines or lines with missing fields are flagged
 *   rather than crashing or silently dropping data.
 *
 * Complexity Summary:
 *   - parse_line:   O(L) time, O(L) space per line
 *   - matches:      O(L) worst-case substring search
 *   - record_entry: O(1) time, O(1) space
 */

#include "core/log_record.hpp"

#include <cctype>
#include <iomanip>
#include <iostream>
#include <string>

using namespace std;
using namespace ilcde;

/* -------------------- Internal String Helpers -------------------- */

static string to_lower_str(const string& s) {
    string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        out.push_back((char)tolower((unsigned char)s[i]));
    }
    return out;
}

static string to_upper_str(const string& s) {
    string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        out.push_back((char)toupper((unsigned char)s[i]));
    }
    return out;
}

static string trim_spaces(const string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t')) {
        --end;
    }
    return s.substr(start, end - start);
}

static bool contains_case_insensitive(const string& haystack, const string& needle) {
    if (needle.empty()) {
        return true;
    }
    if (needle.size() > haystack.size()) {
        return false;
    }
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (tolower((unsigned char)haystack[i + j]) !=
                tolower((unsigned char)needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

static bool is_digit_ch(char c) {
    return c >= '0' && c <= '9';
}

/* Looks up a JSON string value for key like "level":"ERROR" without external deps. */
static bool extract_json_string_field(const string& line,
                                      const string& key,
                                      string& out_value) {
    out_value.clear();
    string pattern = "\"" + key + "\"";
    size_t pos = line.find(pattern);
    if (pos == string::npos) {
        return false;
    }
    pos += pattern.size();
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) {
        ++pos;
    }
    if (pos >= line.size() || line[pos] != ':') {
        return false;
    }
    ++pos;
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) {
        ++pos;
    }
    if (pos >= line.size() || line[pos] != '"') {
        return false;
    }
    ++pos;
    while (pos < line.size()) {
        char c = line[pos];
        if (c == '\\' && pos + 1 < line.size()) {
            out_value.push_back(line[pos + 1]);
            pos += 2;
            continue;
        }
        if (c == '"') {
            return true;
        }
        out_value.push_back(c);
        ++pos;
    }
    /* Unterminated quote indicates malformed JSON line. */
    return false;
}

static bool looks_like_iso_prefix(const string& line) {
    return line.size() >= 19 &&
           is_digit_ch(line[0]) && is_digit_ch(line[1]) &&
           is_digit_ch(line[2]) && is_digit_ch(line[3]) &&
           line[4] == '-' &&
           is_digit_ch(line[5]) && is_digit_ch(line[6]) &&
           line[7] == '-' &&
           is_digit_ch(line[8]) && is_digit_ch(line[9]) &&
           (line[10] == 'T' || line[10] == 't' || line[10] == ' ');
}

static bool looks_like_syslog_prefix(const string& line) {
    static const char* months[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    if (line.size() < 16 || line[3] != ' ' || line[6] != ' ') {
        return false;
    }
    bool valid_month = false;
    for (int i = 0; i < 12; ++i) {
        if (line[0] == months[i][0] &&
            line[1] == months[i][1] &&
            line[2] == months[i][2]) {
            valid_month = true;
            break;
        }
    }
    if (!valid_month) {
        return false;
    }
    return line[9] == ':' && line[12] == ':' &&
           is_digit_ch(line[7]) && is_digit_ch(line[8]);
}

/* -------------------- Enum Conversions -------------------- */

string ilcde::severity_to_string(LogSeverity sev) {
    switch (sev) {
        case SEV_TRACE:   return "TRACE";
        case SEV_DEBUG:   return "DEBUG";
        case SEV_INFO:    return "INFO";
        case SEV_WARN:    return "WARN";
        case SEV_ERROR:   return "ERROR";
        case SEV_FATAL:   return "FATAL";
        default:          return "UNKNOWN";
    }
}

LogSeverity ilcde::parse_severity_token(const string& token) {
    string upper = to_upper_str(trim_spaces(token));
    if (upper.size() >= 2 && upper[0] == '[' && upper[upper.size() - 1] == ']') {
        upper = upper.substr(1, upper.size() - 2);
    }
    if (upper == "TRACE" || upper == "TRC") {
        return SEV_TRACE;
    }
    if (upper == "DEBUG" || upper == "DBG") {
        return SEV_DEBUG;
    }
    if (upper == "INFO" || upper == "INF" || upper == "NOTICE") {
        return SEV_INFO;
    }
    if (upper == "WARN" || upper == "WARNING" || upper == "WRN") {
        return SEV_WARN;
    }
    if (upper == "ERROR" || upper == "ERR" || upper == "SEVERE") {
        return SEV_ERROR;
    }
    if (upper == "FATAL" || upper == "CRIT" || upper == "CRITICAL" ||
        upper == "ALERT" || upper == "EMERG" || upper == "EMERGENCY") {
        return SEV_FATAL;
    }
    return SEV_UNKNOWN;
}

string ilcde::format_to_string(LogFormat fmt) {
    switch (fmt) {
        case FMT_AUTO:       return "auto";
        case FMT_BRACKETED:  return "bracketed";
        case FMT_ISO_PLAIN:  return "iso";
        case FMT_SYSLOG:     return "syslog";
        case FMT_APACHE_CLF: return "clf";
        case FMT_KEY_VALUE:  return "kv";
        case FMT_JSON_LINES: return "json";
        case FMT_PLAIN:      return "plain";
        default:             return "unknown";
    }
}

bool ilcde::parse_format_name(const string& name, LogFormat& out_format) {
    string low = to_lower_str(trim_spaces(name));
    if (low == "auto") {
        out_format = FMT_AUTO;
        return true;
    }
    if (low == "bracketed") {
        out_format = FMT_BRACKETED;
        return true;
    }
    if (low == "iso") {
        out_format = FMT_ISO_PLAIN;
        return true;
    }
    if (low == "syslog") {
        out_format = FMT_SYSLOG;
        return true;
    }
    if (low == "clf" || low == "apache") {
        out_format = FMT_APACHE_CLF;
        return true;
    }
    if (low == "kv" || low == "keyvalue") {
        out_format = FMT_KEY_VALUE;
        return true;
    }
    if (low == "json" || low == "jsonl") {
        out_format = FMT_JSON_LINES;
        return true;
    }
    if (low == "plain") {
        out_format = FMT_PLAIN;
        return true;
    }
    return false;
}

/* -------------------- LogRecord Methods -------------------- */

LogRecord::LogRecord()
    : line_number(0),
      timestamp(""),
      severity(SEV_UNKNOWN),
      source(""),
      message(""),
      raw_line(""),
      ending(LE_NONE),
      detected_format(FMT_PLAIN),
      malformed(false),
      missing_fields(false),
      is_multiline_continuation(false) {}

bool LogRecord::compare_by(const LogRecord& a,
                           const LogRecord& b,
                           LogSortField field,
                           bool descending) {
    int cmp = 0;
    if (field == SORT_LINE_NUMBER || field == SORT_NONE) {
        if (a.line_number < b.line_number) cmp = -1;
        else if (a.line_number > b.line_number) cmp = 1;
    } else if (field == SORT_TIMESTAMP) {
        if (a.timestamp < b.timestamp) cmp = -1;
        else if (a.timestamp > b.timestamp) cmp = 1;
    } else if (field == SORT_SEVERITY) {
        if ((int)a.severity < (int)b.severity) cmp = -1;
        else if ((int)a.severity > (int)b.severity) cmp = 1;
    } else if (field == SORT_SOURCE) {
        if (a.source < b.source) cmp = -1;
        else if (a.source > b.source) cmp = 1;
    }

    if (cmp == 0) {
        return a.line_number < b.line_number;
    }
    return descending ? (cmp > 0) : (cmp < 0);
}

void LogRecord::print_compact() const {
    cout << "L" << line_number << " [" << severity_to_string(severity) << "]";
    if (!timestamp.empty()) {
        cout << " " << timestamp;
    }
    if (!source.empty()) {
        cout << " (" << source << ")";
    }
    cout << " " << message;
    if (malformed) {
        cout << " [MALFORMED]";
    }
    cout << "\n";
}

/* -------------------- LogParseConfig & LogFilterCriteria -------------------- */

LogParseConfig::LogParseConfig()
    : format(FMT_AUTO),
      merge_multiline(true),
      detect_duplicates(true),
      keep_raw_lines(false),
      max_line_bytes(1024 * 1024) {}

LogFilterCriteria::LogFilterCriteria()
    : min_severity(SEV_UNKNOWN),
      substring_query(""),
      source_filter(""),
      start_timestamp(""),
      end_timestamp(""),
      only_malformed(false),
      only_duplicates(false) {}

bool LogFilterCriteria::has_active_filter() const {
    return min_severity != SEV_UNKNOWN ||
           !substring_query.empty() ||
           !source_filter.empty() ||
           !start_timestamp.empty() ||
           !end_timestamp.empty() ||
           only_malformed ||
           only_duplicates;
}

bool LogFilterCriteria::matches(const LogRecord& record, bool is_duplicate) const {
    if (only_malformed && !record.malformed) {
        return false;
    }
    if (only_duplicates && !is_duplicate) {
        return false;
    }
    if (min_severity != SEV_UNKNOWN && (int)record.severity < (int)min_severity) {
        return false;
    }
    if (!source_filter.empty() &&
        !contains_case_insensitive(record.source, source_filter)) {
        return false;
    }
    if (!start_timestamp.empty()) {
        if (record.timestamp.empty() || record.timestamp < start_timestamp) {
            return false;
        }
    }
    if (!end_timestamp.empty()) {
        if (record.timestamp.empty() || record.timestamp > end_timestamp) {
            return false;
        }
    }
    if (!substring_query.empty()) {
        if (!contains_case_insensitive(record.message, substring_query) &&
            !contains_case_insensitive(record.raw_line, substring_query)) {
            return false;
        }
    }
    return true;
}

/* -------------------- LogAggregateStats Methods -------------------- */

LogAggregateStats::LogAggregateStats()
    : total_lines(0),
      total_records(0),
      matched_records(0),
      total_bytes(0),
      malformed_count(0),
      missing_field_count(0),
      multiline_continuation_count(0),
      duplicate_count(0),
      truncated_line_count(0),
      min_timestamp(""),
      max_timestamp(""),
      elapsed_ms(0.0),
      throughput_mb_s(0.0),
      cancelled(false) {
    for (size_t i = 0; i < LOG_SEVERITY_COUNT; ++i) {
        severity_counts[i] = 0;
    }
    for (size_t i = 0; i < 8; ++i) {
        format_counts[i] = 0;
    }
}

void LogAggregateStats::clear() {
    *this = LogAggregateStats();
}

void LogAggregateStats::record_entry(const LogRecord& record,
                                     bool is_duplicate,
                                     bool matched_filter) {
    total_lines += 1;
    if (record.is_multiline_continuation) {
        multiline_continuation_count += 1;
    } else {
        total_records += 1;
    }
    if (matched_filter) {
        matched_records += 1;
    }
    if (record.malformed) {
        malformed_count += 1;
    }
    if (record.missing_fields) {
        missing_field_count += 1;
    }
    if (is_duplicate) {
        duplicate_count += 1;
    }

    size_t sev_idx = (size_t)record.severity;
    if (sev_idx < LOG_SEVERITY_COUNT) {
        severity_counts[sev_idx] += 1;
    }

    size_t fmt_idx = (size_t)record.detected_format;
    if (fmt_idx < 8) {
        format_counts[fmt_idx] += 1;
    }

    if (!record.timestamp.empty()) {
        if (min_timestamp.empty() || record.timestamp < min_timestamp) {
            min_timestamp = record.timestamp;
        }
        if (max_timestamp.empty() || record.timestamp > max_timestamp) {
            max_timestamp = record.timestamp;
        }
    }
}

void LogAggregateStats::finalize(double duration_ms) {
    elapsed_ms = duration_ms;
    if (duration_ms > 0.0 && total_bytes > 0) {
        double mb = (double)total_bytes / (1024.0 * 1024.0);
        throughput_mb_s = mb / (duration_ms / 1000.0);
    } else {
        throughput_mb_s = 0.0;
    }
}

void LogAggregateStats::print_summary() const {
    cout << "=== Log Analysis Summary ===\n"
         << "  Total lines:           " << total_lines << "\n"
         << "  Logical records:       " << total_records << "\n"
         << "  Matched filter:        " << matched_records << "\n"
         << "  Total bytes read:      " << total_bytes << " B\n"
         << "  Exact duplicates:      " << duplicate_count << "\n"
         << "  Malformed lines:       " << malformed_count << "\n"
         << "  Missing-field lines:   " << missing_field_count << "\n"
         << "  Multiline cont.:       " << multiline_continuation_count << "\n"
         << "  Truncated long lines:  " << truncated_line_count << "\n"
         << "  Cancelled:             " << (cancelled ? "yes" : "no") << "\n";
    if (!min_timestamp.empty()) {
        cout << "  Timestamp range:       " << min_timestamp << " .. " << max_timestamp << "\n";
    }
    cout << "  Severity counts:\n"
         << "    TRACE=" << severity_counts[SEV_TRACE]
         << " DEBUG=" << severity_counts[SEV_DEBUG]
         << " INFO=" << severity_counts[SEV_INFO]
         << " WARN=" << severity_counts[SEV_WARN]
         << " ERROR=" << severity_counts[SEV_ERROR]
         << " FATAL=" << severity_counts[SEV_FATAL]
         << " UNKNOWN=" << severity_counts[SEV_UNKNOWN] << "\n"
         << "  Elapsed time:          " << fixed << setprecision(3) << elapsed_ms << " ms\n"
         << "  Throughput:            " << fixed << setprecision(2) << throughput_mb_s << " MB/s\n";
}

/* -------------------- Format-Specific Parsers -------------------- */

static bool try_parse_json_line(const string& line, LogRecord& rec) {
    if (line.empty() || line[0] != '{') {
        return false;
    }
    rec.detected_format = FMT_JSON_LINES;
    if (line[line.size() - 1] != '}') {
        rec.malformed = true;
        rec.message = line;
        return true;
    }

    string ts;
    if (extract_json_string_field(line, "timestamp", ts) ||
        extract_json_string_field(line, "ts", ts) ||
        extract_json_string_field(line, "time", ts)) {
        rec.timestamp = ts;
    }

    string lvl;
    if (extract_json_string_field(line, "level", lvl) ||
        extract_json_string_field(line, "severity", lvl)) {
        rec.severity = parse_severity_token(lvl);
    }

    string src;
    if (extract_json_string_field(line, "source", src) ||
        extract_json_string_field(line, "service", src) ||
        extract_json_string_field(line, "logger", src)) {
        rec.source = src;
    }

    string msg;
    if (extract_json_string_field(line, "message", msg) ||
        extract_json_string_field(line, "msg", msg)) {
        rec.message = msg;
    } else {
        rec.message = line;
    }

    if (rec.timestamp.empty() || rec.severity == SEV_UNKNOWN) {
        rec.missing_fields = true;
    }
    return true;
}

static bool try_parse_bracketed_line(const string& line, LogRecord& rec) {
    if (line.size() < 3 || line[0] != '[') {
        return false;
    }
    size_t close_br = line.find(']');
    if (close_br == string::npos || close_br == 1) {
        return false;
    }
    rec.detected_format = FMT_BRACKETED;
    rec.timestamp = trim_spaces(line.substr(1, close_br - 1));

    size_t pos = close_br + 1;
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) {
        ++pos;
    }
    size_t end_tok = pos;
    while (end_tok < line.size() && line[end_tok] != ' ' && line[end_tok] != '\t') {
        ++end_tok;
    }
    string sev_tok = line.substr(pos, end_tok - pos);
    LogSeverity sev = parse_severity_token(sev_tok);
    if (sev != SEV_UNKNOWN) {
        rec.severity = sev;
        rec.message = trim_spaces(line.substr(end_tok));
    } else {
        rec.severity = SEV_UNKNOWN;
        rec.missing_fields = true;
        rec.message = trim_spaces(line.substr(pos));
    }
    return true;
}

static bool try_parse_iso_line(const string& line, LogRecord& rec) {
    if (!looks_like_iso_prefix(line)) {
        return false;
    }
    rec.detected_format = FMT_ISO_PLAIN;
    size_t ts_end = 10;
    if (line[10] == ' ') {
        /* Advance past the space separating date and HH:MM:SS. */
        ts_end = 11;
    }
    while (ts_end < line.size() && line[ts_end] != ' ' && line[ts_end] != '\t') {
        ++ts_end;
    }
    rec.timestamp = line.substr(0, ts_end);

    size_t pos = ts_end;
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) {
        ++pos;
    }
    size_t end_tok = pos;
    while (end_tok < line.size() && line[end_tok] != ' ' && line[end_tok] != '\t') {
        ++end_tok;
    }
    string sev_tok = line.substr(pos, end_tok - pos);
    LogSeverity sev = parse_severity_token(sev_tok);
    if (sev != SEV_UNKNOWN) {
        rec.severity = sev;
        rec.message = trim_spaces(line.substr(end_tok));
    } else {
        rec.severity = SEV_UNKNOWN;
        rec.missing_fields = true;
        rec.message = trim_spaces(line.substr(pos));
    }
    return true;
}

static bool try_parse_syslog_line(const string& line, LogRecord& rec) {
    if (!looks_like_syslog_prefix(line)) {
        return false;
    }
    rec.detected_format = FMT_SYSLOG;
    rec.timestamp = line.substr(0, 15);
    size_t pos = 15;
    while (pos < line.size() && line[pos] == ' ') {
        ++pos;
    }
    size_t host_end = line.find(' ', pos);
    if (host_end != string::npos) {
        rec.source = line.substr(pos, host_end - pos);
        size_t msg_start = host_end + 1;
        size_t colon = line.find(':', msg_start);
        if (colon != string::npos && colon - msg_start < 40) {
            rec.source += "/" + line.substr(msg_start, colon - msg_start);
            rec.message = trim_spaces(line.substr(colon + 1));
        } else {
            rec.message = trim_spaces(line.substr(msg_start));
        }
    } else {
        rec.missing_fields = true;
        rec.message = line.substr(pos);
    }

    if (contains_case_insensitive(rec.message, "fatal") ||
        contains_case_insensitive(rec.message, "crit")) {
        rec.severity = SEV_FATAL;
    } else if (contains_case_insensitive(rec.message, "error") ||
               contains_case_insensitive(rec.message, "fail")) {
        rec.severity = SEV_ERROR;
    } else if (contains_case_insensitive(rec.message, "warn")) {
        rec.severity = SEV_WARN;
    } else {
        rec.severity = SEV_INFO;
    }
    return true;
}

static bool try_parse_kv_line(const string& line, LogRecord& rec) {
    if (line.find('=') == string::npos) {
        return false;
    }
    size_t found_pairs = 0;
    size_t pos = 0;
    while (pos < line.size()) {
        while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) {
            ++pos;
        }
        size_t eq = line.find('=', pos);
        if (eq == string::npos) {
            break;
        }
        string key = to_lower_str(trim_spaces(line.substr(pos, eq - pos)));
        size_t val_start = eq + 1;
        size_t next_pos = val_start;
        string val;
        if (val_start < line.size() && line[val_start] == '"') {
            size_t close_q = line.find('"', val_start + 1);
            if (close_q == string::npos) {
                rec.malformed = true;
                val = line.substr(val_start + 1);
                next_pos = line.size();
            } else {
                val = line.substr(val_start + 1, close_q - val_start - 1);
                next_pos = close_q + 1;
            }
        } else {
            size_t sp = line.find(' ', val_start);
            if (sp == string::npos) {
                val = line.substr(val_start);
                next_pos = line.size();
            } else {
                val = line.substr(val_start, sp - val_start);
                next_pos = sp + 1;
            }
        }

        if (key == "ts" || key == "time" || key == "timestamp") {
            rec.timestamp = val;
            found_pairs += 1;
        } else if (key == "level" || key == "severity" || key == "lvl") {
            rec.severity = parse_severity_token(val);
            found_pairs += 1;
        } else if (key == "source" || key == "service" || key == "host") {
            rec.source = val;
            found_pairs += 1;
        } else if (key == "msg" || key == "message") {
            rec.message = val;
            found_pairs += 1;
        }
        pos = next_pos;
    }

    if (found_pairs == 0) {
        return false;
    }
    rec.detected_format = FMT_KEY_VALUE;
    if (rec.message.empty()) {
        rec.message = line;
    }
    if (rec.timestamp.empty() || rec.severity == SEV_UNKNOWN) {
        rec.missing_fields = true;
    }
    return true;
}

/* -------------------- LogParser Public Methods -------------------- */

bool LogParser::is_multiline_continuation(const string& line) {
    if (line.empty()) {
        return false;
    }
    if (line[0] == ' ' || line[0] == '\t') {
        return true;
    }
    if (line.compare(0, 10, "Caused by:") == 0 ||
        line.compare(0, 9, "Traceback") == 0 ||
        line.compare(0, 3, "at ") == 0) {
        return true;
    }
    return false;
}

void LogParser::parse_line(uint64_t line_number,
                           const string& raw_line,
                           LineEnding ending,
                           const LogParseConfig& config,
                           LogRecord& out_record) {
    out_record = LogRecord();
    out_record.line_number = line_number;
    out_record.ending = ending;
    if (config.keep_raw_lines) {
        out_record.raw_line = raw_line;
    }

    if (raw_line.empty()) {
        out_record.detected_format = FMT_PLAIN;
        out_record.missing_fields = true;
        return;
    }

    if (config.merge_multiline && is_multiline_continuation(raw_line)) {
        out_record.is_multiline_continuation = true;
        out_record.detected_format = FMT_PLAIN;
        out_record.message = trim_spaces(raw_line);
        return;
    }

    bool parsed = false;
    if (config.format == FMT_AUTO) {
        parsed = try_parse_json_line(raw_line, out_record) ||
                 try_parse_bracketed_line(raw_line, out_record) ||
                 try_parse_iso_line(raw_line, out_record) ||
                 try_parse_syslog_line(raw_line, out_record) ||
                 try_parse_kv_line(raw_line, out_record);
    } else if (config.format == FMT_JSON_LINES) {
        parsed = try_parse_json_line(raw_line, out_record);
        if (!parsed) out_record.malformed = true;
    } else if (config.format == FMT_BRACKETED) {
        parsed = try_parse_bracketed_line(raw_line, out_record);
        if (!parsed) out_record.malformed = true;
    } else if (config.format == FMT_ISO_PLAIN) {
        parsed = try_parse_iso_line(raw_line, out_record);
        if (!parsed) out_record.malformed = true;
    } else if (config.format == FMT_SYSLOG) {
        parsed = try_parse_syslog_line(raw_line, out_record);
        if (!parsed) out_record.malformed = true;
    } else if (config.format == FMT_KEY_VALUE) {
        parsed = try_parse_kv_line(raw_line, out_record);
        if (!parsed) out_record.malformed = true;
    }

    if (!parsed) {
        out_record.detected_format = FMT_PLAIN;
        out_record.message = raw_line;
        /* Best-effort severity fallback for plain lines. */
        if (contains_case_insensitive(raw_line, "FATAL") ||
            contains_case_insensitive(raw_line, "CRITICAL")) {
            out_record.severity = SEV_FATAL;
        } else if (contains_case_insensitive(raw_line, "ERROR")) {
            out_record.severity = SEV_ERROR;
        } else if (contains_case_insensitive(raw_line, "WARN")) {
            out_record.severity = SEV_WARN;
        } else if (contains_case_insensitive(raw_line, "INFO")) {
            out_record.severity = SEV_INFO;
        } else if (contains_case_insensitive(raw_line, "DEBUG")) {
            out_record.severity = SEV_DEBUG;
        } else if (contains_case_insensitive(raw_line, "TRACE")) {
            out_record.severity = SEV_TRACE;
        } else {
            out_record.missing_fields = true;
        }
    }
}
