/*
 * File: src/preprocessor.cpp
 * Purpose:
 *   Implements Preprocessor using fast deterministic character scanners
 *   for timestamps, UUIDs, IPv4 addresses, hex literals, and numeric IDs
 *   (SRS FR-03, FR-04, TC-02, TC-03, TC-09).
 *
 * Key Idea:
 *   At each word boundary, candidate recognizers are tested in strict
 *   priority order: TIME -> UUID -> IP -> HEX -> ID. Matched tokens are
 *   replaced in the internal template by SENTINEL_CHAR (0x1F) + type byte,
 *   and their original substrings are saved in exact order. Any literal
 *   0x1F byte is escaped as 0x1F 0x00 so decoding is 100% unambiguous.
 *
 * Complexity Summary:
 *   - Time:  O(L) per log line (bounded local lookahead, no regex backtracking)
 *   - Space: O(L) for the normalized template and extracted parameter list
 */

#include "core/preprocessor.hpp"

#include <cctype>
#include <iostream>
#include <string>

using namespace std;
using namespace ilcde;

/*
 * Helper: is_ascii_digit
 *   Safe unsigned-char wrapper checking whether ch is '0'..'9'.
 */
static bool is_ascii_digit(char ch) {
    return ch >= '0' && ch <= '9';
}

/*
 * Helper: is_ascii_hex
 *   Checks whether ch is a valid hexadecimal digit ('0'..'9', 'a'..'f', 'A'..'F').
 */
static bool is_ascii_hex(char ch) {
    return (ch >= '0' && ch <= '9') ||
           (ch >= 'a' && ch <= 'f') ||
           (ch >= 'A' && ch <= 'F');
}

/*
 * Helper: is_word_char
 *   Defines token boundaries so embedded digits inside identifiers like
 *   "eth0", "sha256", "v2", or "x86_64" are not split into variables.
 */
static bool is_word_char(char ch) {
    unsigned char uch = (unsigned char)ch;
    return isalnum(uch) != 0 || ch == '_';
}

/*
 * Helper: is_end_boundary
 *   Returns true if position 'end' is at end-of-string or a non-word character.
 */
static bool is_end_boundary(const string& s, size_t end) {
    return end >= s.size() || !is_word_char(s[end]);
}

/*
 * Helper: parse_fixed_digits
 *   Reads exactly 'count' ASCII digits starting at 'pos' and stores their
 *   integer value in out_value. Returns false if out of bounds or non-digit.
 */
static bool parse_fixed_digits(const string& s, size_t pos, size_t count, int& out_value) {
    if (pos + count > s.size()) {
        return false;
    }
    int value = 0;
    for (size_t i = 0; i < count; ++i) {
        if (!is_ascii_digit(s[pos + i])) {
            return false;
        }
        value = value * 10 + (s[pos + i] - '0');
    }
    out_value = value;
    return true;
}

/*
 * Helper: match_month_abbrev
 *   Checks whether s[pos..pos+2] matches a standard 3-letter English month
 *   abbreviation ("Jan".."Dec"). Case-insensitive on the 2nd/3rd letters
 *   is avoided only for the leading capital to reduce false matches.
 */
static bool match_month_abbrev(const string& s, size_t pos) {
    if (pos + 3 > s.size()) {
        return false;
    }
    const char* months[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    for (int i = 0; i < 12; ++i) {
        if (s[pos] == months[i][0] &&
            s[pos + 1] == months[i][1] &&
            s[pos + 2] == months[i][2]) {
            return true;
        }
    }
    return false;
}

/*
 * Helper: match_hms_time
 *   Matches HH:MM:SS (00..23 : 00..59 : 00..60) with optional fractional
 *   seconds (.digits or ,digits, 1..9 digits). Returns matched length or 0.
 */
static size_t match_hms_time(const string& s, size_t pos) {
    if (pos + 8 > s.size()) {
        return 0;
    }
    if (s[pos + 2] != ':' || s[pos + 5] != ':') {
        return 0;
    }
    int hour = 0;
    int minute = 0;
    int second = 0;
    if (!parse_fixed_digits(s, pos, 2, hour) ||
        !parse_fixed_digits(s, pos + 3, 2, minute) ||
        !parse_fixed_digits(s, pos + 6, 2, second)) {
        return 0;
    }
    if (hour > 23 || minute > 59 || second > 60) {
        return 0;
    }

    size_t end = pos + 8;
    if (end < s.size() && (s[end] == '.' || s[end] == ',')) {
        size_t frac = end + 1;
        size_t frac_digits = 0;
        while (frac < s.size() && is_ascii_digit(s[frac]) && frac_digits < 9) {
            ++frac;
            ++frac_digits;
        }
        if (frac_digits > 0) {
            end = frac;
        }
    }
    return end - pos;
}

/*
 * Helper: match_hm_time
 *   Matches HH:MM (00..23 : 00..59) provided it is NOT immediately followed
 *   by ':' and a digit (so HH:MM:SS is handled as a full timestamp).
 */
static size_t match_hm_time(const string& s, size_t pos) {
    if (pos + 5 > s.size() || s[pos + 2] != ':') {
        return 0;
    }
    int hour = 0;
    int minute = 0;
    if (!parse_fixed_digits(s, pos, 2, hour) ||
        !parse_fixed_digits(s, pos + 3, 2, minute)) {
        return 0;
    }
    if (hour > 23 || minute > 59) {
        return 0;
    }
    if (pos + 6 < s.size() && s[pos + 5] == ':' && is_ascii_digit(s[pos + 6])) {
        return 0;
    }
    return 5;
}

/*
 * Helper: match_timezone_suffix
 *   Matches optional ISO-8601 timezone designators: 'Z'/'z', "+HH:MM",
 *   "-HH:MM", "+HHMM", or "-HHMM". Returns length consumed (or 0).
 */
static size_t match_timezone_suffix(const string& s, size_t pos) {
    if (pos >= s.size()) {
        return 0;
    }
    if (s[pos] == 'Z' || s[pos] == 'z') {
        return 1;
    }
    if (s[pos] == '+' || s[pos] == '-') {
        int tz_h = 0;
        int tz_m = 0;
        if (pos + 6 <= s.size() && s[pos + 3] == ':' &&
            parse_fixed_digits(s, pos + 1, 2, tz_h) &&
            parse_fixed_digits(s, pos + 4, 2, tz_m) &&
            tz_h <= 23 && tz_m <= 59) {
            return 6;
        }
        if (pos + 5 <= s.size() &&
            parse_fixed_digits(s, pos + 1, 2, tz_h) &&
            parse_fixed_digits(s, pos + 3, 2, tz_m) &&
            tz_h <= 23 && tz_m <= 59) {
            return 5;
        }
    }
    return 0;
}

/*
 * Helper: match_timestamp
 *   Recognizes common log timestamp formats in priority order:
 *     1. ISO-8601 / slash date (+ optional time, fractional sec, timezone)
 *     2. Apache / Common Log format: DD/Mon/YYYY:HH:MM:SS [+-]DDDD
 *     3. Syslog format: Mon DD HH:MM:SS or Mon  D HH:MM:SS
 *     4. Clock time: HH:MM:SS[.fff] or HH:MM
 *   Returns matched byte length, or 0 if s[pos] is not a timestamp.
 */
static size_t match_timestamp(const string& s, size_t pos) {
    const size_t n = s.size();

    /* 1. ISO-8601 / YYYY-MM-DD or YYYY/MM/DD (+ optional time & timezone) */
    if (pos + 10 <= n) {
        char sep = s[pos + 4];
        if ((sep == '-' || sep == '/') && s[pos + 7] == sep) {
            int year = 0;
            int month = 0;
            int day = 0;
            if (parse_fixed_digits(s, pos, 4, year) &&
                parse_fixed_digits(s, pos + 5, 2, month) &&
                parse_fixed_digits(s, pos + 8, 2, day) &&
                month >= 1 && month <= 12 && day >= 1 && day <= 31) {
                size_t end = pos + 10;
                if (end < n && (s[end] == 'T' || s[end] == 't' || s[end] == ' ')) {
                    size_t time_pos = end + 1;
                    size_t tlen = match_hms_time(s, time_pos);
                    if (tlen == 0) {
                        tlen = match_hm_time(s, time_pos);
                    }
                    if (tlen > 0) {
                        end = time_pos + tlen;
                        size_t tzlen = match_timezone_suffix(s, end);
                        end += tzlen;
                    }
                }
                if (is_end_boundary(s, end)) {
                    return end - pos;
                }
            }
        }
    }

    /* 2. Apache / Common Log date: DD/Mon/YYYY:HH:MM:SS [+-]DDDD */
    if (pos + 20 <= n && s[pos + 2] == '/' && s[pos + 6] == '/' && s[pos + 11] == ':') {
        int day = 0;
        int year = 0;
        if (parse_fixed_digits(s, pos, 2, day) && day >= 1 && day <= 31 &&
            match_month_abbrev(s, pos + 3) &&
            parse_fixed_digits(s, pos + 7, 4, year)) {
            size_t tlen = match_hms_time(s, pos + 12);
            if (tlen > 0) {
                size_t end = pos + 12 + tlen;
                /* Optional space followed by +HHMM or -HHMM offset */
                if (end + 6 <= n && s[end] == ' ' &&
                    (s[end + 1] == '+' || s[end + 1] == '-')) {
                    int tz_h = 0;
                    int tz_m = 0;
                    if (parse_fixed_digits(s, end + 2, 2, tz_h) &&
                        parse_fixed_digits(s, end + 4, 2, tz_m) &&
                        tz_h <= 23 && tz_m <= 59) {
                        end += 6;
                    }
                }
                if (is_end_boundary(s, end)) {
                    return end - pos;
                }
            }
        }
    }

    /* 3. Syslog date: "Mon DD HH:MM:SS" or "Mon  D HH:MM:SS" */
    if (pos + 15 <= n && match_month_abbrev(s, pos) && s[pos + 3] == ' ' && s[pos + 6] == ' ') {
        int day = 0;
        bool valid_day = false;
        if (s[pos + 4] == ' ' && is_ascii_digit(s[pos + 5])) {
            day = s[pos + 5] - '0';
            valid_day = (day >= 1 && day <= 9);
        } else if (parse_fixed_digits(s, pos + 4, 2, day)) {
            valid_day = (day >= 1 && day <= 31);
        }
        if (valid_day) {
            size_t tlen = match_hms_time(s, pos + 7);
            if (tlen > 0 && is_end_boundary(s, pos + 7 + tlen)) {
                return 7 + tlen;
            }
        }
    }

    /* 4. Standalone clock time: HH:MM:SS[.fff] or HH:MM */
    size_t hms_len = match_hms_time(s, pos);
    if (hms_len > 0 && is_end_boundary(s, pos + hms_len)) {
        return hms_len;
    }

    size_t hm_len = match_hm_time(s, pos);
    if (hm_len > 0 && is_end_boundary(s, pos + hm_len)) {
        return hm_len;
    }

    return 0;
}

/*
 * Helper: match_uuid
 *   Matches a canonical 36-character UUID in 8-4-4-4-12 hexadecimal format,
 *   ensuring it terminates at a non-word boundary.
 */
static size_t match_uuid(const string& s, size_t pos) {
    if (pos + 36 > s.size()) {
        return 0;
    }
    for (size_t i = 0; i < 36; ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (s[pos + i] != '-') {
                return 0;
            }
        } else if (!is_ascii_hex(s[pos + i])) {
            return 0;
        }
    }
    if (!is_end_boundary(s, pos + 36)) {
        return 0;
    }
    return 36;
}

/*
 * Helper: match_ipv4
 *   Matches a valid IPv4 address (four dot-separated decimal octets in 0..255).
 *   Rejects 5-part dotted strings like "1.2.3.4.5", while allowing trailing
 *   ":port" so "10.0.0.8:8080" splits cleanly into "{IP}:{ID}".
 */
static size_t match_ipv4(const string& s, size_t pos) {
    /* Do not match a suffix of a longer dotted numeric sequence (e.g., 1.2.3.4.5). */
    if (pos >= 2 && s[pos - 1] == '.' && is_ascii_digit(s[pos - 2])) {
        return 0;
    }
    const size_t n = s.size();
    size_t cursor = pos;

    for (int part = 0; part < 4; ++part) {
        if (part > 0) {
            if (cursor >= n || s[cursor] != '.') {
                return 0;
            }
            ++cursor;
        }

        int value = 0;
        int digits = 0;
        while (cursor < n && is_ascii_digit(s[cursor])) {
            value = value * 10 + (s[cursor] - '0');
            ++cursor;
            ++digits;
            if (digits > 3) {
                return 0;
            }
        }
        if (digits == 0 || value > 255) {
            return 0;
        }
    }

    /* Reject extra dotted numeric segment such as 1.2.3.4.5. */
    if (cursor + 1 < n && s[cursor] == '.' && is_ascii_digit(s[cursor + 1])) {
        return 0;
    }
    if (!is_end_boundary(s, cursor)) {
        return 0;
    }
    return cursor - pos;
}

/*
 * Helper: match_hex
 *   Matches a hexadecimal literal starting with "0x" or "0X" followed by
 *   one or more hex digits, ending at a non-word boundary.
 */
static size_t match_hex(const string& s, size_t pos) {
    const size_t n = s.size();
    if (pos + 3 > n) {
        return 0;
    }
    if (s[pos] != '0' || (s[pos + 1] != 'x' && s[pos + 1] != 'X')) {
        return 0;
    }

    size_t cursor = pos + 2;
    size_t hex_digits = 0;
    while (cursor < n && is_ascii_hex(s[cursor])) {
        ++cursor;
        ++hex_digits;
    }
    if (hex_digits == 0 || !is_end_boundary(s, cursor)) {
        return 0;
    }
    return cursor - pos;
}

/*
 * Helper: can_start_negative_number
 *   Allows a leading '-' sign to be attached to a number only when preceded
 *   by start-of-line, whitespace, or common delimiter characters.
 */
static bool can_start_negative_number(const string& s, size_t pos) {
    if (pos == 0) {
        return true;
    }
    char prev = s[pos - 1];
    unsigned char uprev = (unsigned char)prev;
    return isspace(uprev) != 0 ||
           prev == '=' || prev == ':' || prev == '[' || prev == '(' || prev == ',';
}

/*
 * Helper: match_number
 *   Matches standalone signed or unsigned integers and single-decimal floats.
 *   Rejects multi-dot sequences (like "1.2.3" or invalid IP "999.1.2.3") so
 *   only complete numeric values become {ID}.
 */
static size_t match_number(const string& s, size_t pos) {
    /* Do not match middle/trailing segments of a dotted token (e.g., 1.2.3 or 999.1.2.3). */
    if (pos >= 2 && s[pos - 1] == '.' && is_ascii_digit(s[pos - 2])) {
        return 0;
    }
    const size_t n = s.size();
    size_t cursor = pos;

    if (s[cursor] == '-') {
        if (!can_start_negative_number(s, pos) || cursor + 1 >= n || !is_ascii_digit(s[cursor + 1])) {
            return 0;
        }
        ++cursor;
    } else if (!is_ascii_digit(s[cursor])) {
        return 0;
    }

    while (cursor < n && is_ascii_digit(s[cursor])) {
        ++cursor;
    }

    /* Optional single fractional decimal part (.digits). */
    if (cursor + 1 < n && s[cursor] == '.' && is_ascii_digit(s[cursor + 1])) {
        size_t frac = cursor + 1;
        while (frac < n && is_ascii_digit(s[frac])) {
            ++frac;
        }
        cursor = frac;
    }

    /* Do not consume a prefix of a multi-dot token (e.g., 1.2.3 or 999.1.2.3). */
    if (cursor + 1 < n && s[cursor] == '.' && is_ascii_digit(s[cursor + 1])) {
        return 0;
    }
    if (!is_end_boundary(s, cursor)) {
        return 0;
    }
    return cursor - pos;
}

/*
 * Method: Preprocessor::param_type_placeholder
 *   Maps each internal ParamType enum value to its display token string.
 */
string Preprocessor::param_type_placeholder(ParamType type) {
    if (type == PARAM_TIME) {
        return "{TIME}";
    }
    if (type == PARAM_UUID) {
        return "{UUID}";
    }
    if (type == PARAM_IP) {
        return "{IP}";
    }
    if (type == PARAM_HEX) {
        return "{HEX}";
    }
    if (type == PARAM_ID) {
        return "{ID}";
    }
    return "";
}

/*
 * Method: Preprocessor::normalize_entry
 *   Tokenizes a single RawLogEntry left-to-right:
 *     1. Literal SENTINEL_CHAR bytes are escaped as SENTINEL_CHAR + 0x00.
 *     2. At valid token start boundaries, variable matchers run in priority
 *        order: TIME -> UUID -> IP -> HEX -> ID.
 *     3. Matched substrings are appended to out_entry.params and replaced
 *        with SENTINEL_CHAR + type byte in out_entry.normalized_template.
 *     4. All other bytes are copied verbatim.
 */
void Preprocessor::normalize_entry(const RawLogEntry& raw_entry,
                                   NormalizedEntry& out_entry) {
    out_entry.normalized_template.clear();
    out_entry.params.clear();
    out_entry.ending = raw_entry.ending;

    const string& s = raw_entry.content;
    const size_t n = s.size();
    out_entry.normalized_template.reserve(n);

    size_t pos = 0;
    while (pos < n) {
        /* Escape literal 0x1F bytes so they can never mimic a placeholder. */
        if (s[pos] == SENTINEL_CHAR) {
            out_entry.normalized_template.push_back(SENTINEL_CHAR);
            out_entry.normalized_template.push_back((char)PARAM_ESC_LITERAL);
            ++pos;
            continue;
        }

        const bool at_start = (pos == 0 || !is_word_char(s[pos - 1]));
        if (at_start) {
            size_t match_len = 0;
            ParamType matched_type = PARAM_ID;

            match_len = match_timestamp(s, pos);
            if (match_len > 0) {
                matched_type = PARAM_TIME;
            } else {
                match_len = match_uuid(s, pos);
                if (match_len > 0) {
                    matched_type = PARAM_UUID;
                } else {
                    match_len = match_ipv4(s, pos);
                    if (match_len > 0) {
                        matched_type = PARAM_IP;
                    } else {
                        match_len = match_hex(s, pos);
                        if (match_len > 0) {
                            matched_type = PARAM_HEX;
                        } else {
                            match_len = match_number(s, pos);
                            if (match_len > 0) {
                                matched_type = PARAM_ID;
                            }
                        }
                    }
                }
            }

            if (match_len > 0) {
                out_entry.normalized_template.push_back(SENTINEL_CHAR);
                out_entry.normalized_template.push_back((char)matched_type);
                out_entry.params.push_back(s.substr(pos, match_len));
                pos += match_len;
                continue;
            }
        }

        /* Non-variable byte: copy verbatim (preserves tabs, UTF-8, '\0', braces). */
        out_entry.normalized_template.push_back(s[pos]);
        ++pos;
    }
}

/*
 * Method: Preprocessor::normalize_all
 *   Applies normalize_entry to every raw log entry in sequence.
 */
void Preprocessor::normalize_all(const DynamicArray<RawLogEntry>& raw_entries,
                                 DynamicArray<NormalizedEntry>& out_entries) {
    out_entries.clear();
    out_entries.reserve(raw_entries.size());

    for (size_t i = 0; i < raw_entries.size(); ++i) {
        NormalizedEntry norm;
        normalize_entry(raw_entries[i], norm);
        out_entries.push_back(norm);
    }
}

/*
 * Method: Preprocessor::count_template_slots
 *   Walks normalized_template and counts every parameter sentinel marker
 *   whose tag byte is in [PARAM_TIME..PARAM_ID].
 */
size_t Preprocessor::count_template_slots(const string& normalized_template) {
    size_t count = 0;
    const size_t n = normalized_template.size();
    for (size_t i = 0; i < n; ++i) {
        if (normalized_template[i] == SENTINEL_CHAR && i + 1 < n) {
            unsigned char tag = (unsigned char)normalized_template[i + 1];
            if (tag >= PARAM_TIME && tag <= PARAM_ID) {
                ++count;
            }
            ++i;
        }
    }
    return count;
}

/*
 * Method: Preprocessor::reconstruct_line
 *   Expands normalized_template byte by byte:
 *     - SENTINEL_CHAR + PARAM_ESC_LITERAL emits a single literal 0x1F byte.
 *     - SENTINEL_CHAR + (PARAM_TIME..PARAM_ID) copies param_pool[cursor++].
 *     - Any other byte is copied verbatim.
 *   Validates every sentinel pair and cursor bound to catch corrupted data.
 */
bool Preprocessor::reconstruct_line(const string& normalized_template,
                                    const DynamicArray<string>& param_pool,
                                    size_t& inout_param_cursor,
                                    string& out_content,
                                    string& out_error) {
    out_content.clear();
    out_error.clear();

    const size_t n = normalized_template.size();
    out_content.reserve(n);

    for (size_t i = 0; i < n; ++i) {
        char ch = normalized_template[i];
        if (ch == SENTINEL_CHAR) {
            if (i + 1 >= n) {
                out_content.clear();
                out_error = "Corrupted template: trailing sentinel byte without type tag.";
                return false;
            }

            unsigned char tag = (unsigned char)normalized_template[i + 1];
            ++i;

            if (tag == PARAM_ESC_LITERAL) {
                out_content.push_back(SENTINEL_CHAR);
            } else if (tag >= PARAM_TIME && tag <= PARAM_ID) {
                if (inout_param_cursor >= param_pool.size()) {
                    out_content.clear();
                    out_error = "Corrupted stream: missing parameter value for template slot.";
                    return false;
                }
                out_content.append(param_pool[inout_param_cursor]);
                ++inout_param_cursor;
            } else {
                out_content.clear();
                out_error = "Corrupted template: invalid placeholder type tag.";
                return false;
            }
        } else {
            out_content.push_back(ch);
        }
    }

    return true;
}

/*
 * Method: Preprocessor::reconstruct_entry
 *   Rebuilds a single RawLogEntry from a NormalizedEntry, confirming that
 *   every extracted parameter value was consumed.
 */
bool Preprocessor::reconstruct_entry(const NormalizedEntry& norm_entry,
                                     RawLogEntry& out_raw_entry,
                                     string& out_error) {
    size_t cursor = 0;
    if (!reconstruct_line(norm_entry.normalized_template,
                          norm_entry.params,
                          cursor,
                          out_raw_entry.content,
                          out_error)) {
        return false;
    }

    if (cursor != norm_entry.params.size()) {
        out_raw_entry.content.clear();
        out_error = "NormalizedEntry mismatch: unused parameter values remain.";
        return false;
    }

    out_raw_entry.ending = norm_entry.ending;
    return true;
}

/*
 * Method: Preprocessor::format_template_for_display
 *   Converts internal sentinel markers to human-readable tokens such as
 *   {TIME}, {UUID}, {IP}, {HEX}, and {ID} for CLI display and logs.
 */
string Preprocessor::format_template_for_display(const string& normalized_template) {
    string display;
    const size_t n = normalized_template.size();
    display.reserve(n);

    for (size_t i = 0; i < n; ++i) {
        char ch = normalized_template[i];
        if (ch == SENTINEL_CHAR && i + 1 < n) {
            unsigned char tag = (unsigned char)normalized_template[i + 1];
            ++i;
            if (tag == PARAM_ESC_LITERAL) {
                display.push_back(SENTINEL_CHAR);
            } else if (tag >= PARAM_TIME && tag <= PARAM_ID) {
                display.append(param_type_placeholder((ParamType)tag));
            } else {
                display.append("{?}");
            }
        } else {
            display.push_back(ch);
        }
    }

    return display;
}
