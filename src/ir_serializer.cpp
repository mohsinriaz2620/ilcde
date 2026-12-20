/*
 * File: src/ir_serializer.cpp
 * Purpose:
 *   Implements IRSerializer for compact binary encoding and strictly
 *   validated decoding of DeduplicatedStream Intermediate Representation
 *   (SRS FR-08, FR-14, NFR-07, Section 7.1 Stage 6).
 *
 * Key Idea:
 *   Grouping all templates first, compact 1-byte entry descriptors second,
 *   and all variable parameter strings contiguously last puts similar
 *   prefixes (timestamps, IP subnets, common IDs) right next to each other
 *   so Phase 3 LZ77 compression achieves much stronger ratios.
 *
 * Complexity Summary:
 *   - serialize / deserialize: O(M) time, O(M) space (M = IR byte size)
 */

#include "core/ir_serializer.hpp"

#include <climits>
#include <iostream>
#include <string>

#include "core/preprocessor.hpp"
#include "ds/dynamic_array.hpp"

using namespace std;
using namespace ilcde;

/*
 * Helper: write_length_prefixed
 *   Appends a VarInt byte length followed immediately by raw string bytes.
 *   Handles empty strings and strings containing embedded '\0' bytes safely.
 */
static void write_length_prefixed(const string& text, string& out_bytes) {
    IRSerializer::write_varint((uint64_t)text.size(), out_bytes);
    out_bytes.append(text);
}

/*
 * Helper: read_length_prefixed
 *   Reads a VarInt byte length and extracts exactly that many raw bytes
 *   from in_bytes, verifying bounds before slicing.
 */
static bool read_length_prefixed(const string& in_bytes,
                                 size_t& inout_cursor,
                                 string& out_text,
                                 string& out_error) {
    uint64_t len64 = 0;
    if (!IRSerializer::read_varint(in_bytes, inout_cursor, len64, out_error)) {
        return false;
    }

    const size_t remaining = in_bytes.size() - inout_cursor;
    if (len64 > (uint64_t)remaining) {
        out_error = "Corrupted IR stream: length-prefixed string exceeds buffer.";
        return false;
    }

    const size_t len = (size_t)len64;
    out_text = in_bytes.substr(inout_cursor, len);
    inout_cursor += len;
    return true;
}

/*
 * Helper: validate_template_sentinels
 *   Verifies that every SENTINEL_CHAR inside a deserialized template is
 *   followed by a valid ParamType byte (0..5) and returns its slot count.
 */
static bool validate_template_sentinels(const string& tpl,
                                        size_t& out_slots,
                                        string& out_error) {
    out_slots = 0;
    const size_t n = tpl.size();

    for (size_t i = 0; i < n; ++i) {
        if (tpl[i] == SENTINEL_CHAR) {
            if (i + 1 >= n) {
                out_error = "Corrupted IR template: dangling sentinel byte.";
                return false;
            }
            unsigned char tag = (unsigned char)tpl[i + 1];
            ++i;
            if (tag == PARAM_ESC_LITERAL) {
                /* Escaped literal 0x1F byte consumes no parameter value. */
            } else if (tag >= PARAM_TIME && tag <= PARAM_ID) {
                out_slots += 1;
            } else {
                out_error = "Corrupted IR template: invalid placeholder type tag.";
                return false;
            }
        }
    }

    return true;
}

/*
 * Method: IRSerializer::write_varint
 *   Encodes value as unsigned LEB128: emits 7 bits per byte with bit 7 set
 *   on every byte except the last.
 */
void IRSerializer::write_varint(uint64_t value, string& out_bytes) {
    do {
        unsigned char byte = (unsigned char)(value & 0x7FULL);
        value >>= 7;
        if (value != 0) {
            byte = (unsigned char)(byte | 0x80U);
        }
        out_bytes.push_back((char)byte);
    } while (value != 0);
}

/*
 * Method: IRSerializer::read_varint
 *   Decodes unsigned LEB128 starting at inout_cursor. Detects truncation
 *   and prevents shift overflow beyond 64 bits (max 10 bytes).
 */
bool IRSerializer::read_varint(const string& in_bytes,
                               size_t& inout_cursor,
                               uint64_t& out_value,
                               string& out_error) {
    out_value = 0;
    int shift = 0;

    for (int step = 0; step < 10; ++step) {
        if (inout_cursor >= in_bytes.size()) {
            out_error = "Corrupted IR stream: unexpected EOF while reading varint.";
            return false;
        }

        unsigned char byte = (unsigned char)in_bytes[inout_cursor];
        ++inout_cursor;

        /* On the 10th byte, only bit 0 may be set for a valid uint64_t. */
        if (step == 9 && (byte & 0xFEU) != 0) {
            out_error = "Corrupted IR stream: varint overflows 64-bit integer.";
            return false;
        }

        out_value |= ((uint64_t)(byte & 0x7FU)) << shift;
        if ((byte & 0x80U) == 0) {
            return true;
        }
        shift += 7;
    }

    out_error = "Corrupted IR stream: malformed varint sequence.";
    return false;
}

/*
 * Method: IRSerializer::serialize
 *   Packs the DeduplicatedStream into a compact binary byte string:
 *     1. 3-byte magic header "IR\x01"
 *     2. Section counts (templates, records, params)
 *     3. Template Dictionary block
 *     4. Entry Descriptor stream (1-byte control header + optional high bits)
 *     5. Contiguous Parameter Value Pool
 */
bool IRSerializer::serialize(const DeduplicatedStream& stream,
                             string& out_bytes,
                             string& out_error) {
    out_bytes.clear();
    out_error.clear();

    /* 1. Write 3-byte IR magic and format version. */
    out_bytes.push_back('I');
    out_bytes.push_back('R');
    out_bytes.push_back('\x01');

    /* 2. Write section counts. */
    write_varint((uint64_t)stream.templates.size(), out_bytes);
    write_varint((uint64_t)stream.records.size(), out_bytes);
    write_varint((uint64_t)stream.param_pool.size(), out_bytes);

    /* 3. Write Template Dictionary block. */
    for (size_t t = 0; t < stream.templates.size(); ++t) {
        write_length_prefixed(stream.templates[t], out_bytes);
    }

    /* 4. Write compact Entry Descriptor stream. */
    for (size_t i = 0; i < stream.records.size(); ++i) {
        const DedupRecord& rec = stream.records[i];

        if (rec.ending < LE_NONE || rec.ending > LE_CR) {
            out_bytes.clear();
            out_error = "Cannot serialize IR: invalid line-ending tag.";
            return false;
        }
        if (rec.ref_id < 0) {
            out_bytes.clear();
            out_error = "Cannot serialize IR: negative record reference ID.";
            return false;
        }
        if (rec.is_exact_dup && (size_t)rec.ref_id >= i) {
            out_bytes.clear();
            out_error = "Cannot serialize IR: exact-dup must reference an earlier entry.";
            return false;
        }
        if (!rec.is_exact_dup && (size_t)rec.ref_id >= stream.templates.size()) {
            out_bytes.clear();
            out_error = "Cannot serialize IR: template reference out of bounds.";
            return false;
        }

        unsigned char ctrl = 0;
        if (rec.is_exact_dup) {
            ctrl = (unsigned char)(ctrl | 0x80U);
        }
        ctrl = (unsigned char)(ctrl | (((unsigned char)rec.ending & 0x03U) << 5));

        const bool has_continuation = (rec.ref_id >= 16);
        if (has_continuation) {
            ctrl = (unsigned char)(ctrl | 0x10U);
        }
        ctrl = (unsigned char)(ctrl | (unsigned char)(rec.ref_id & 0x0F));

        out_bytes.push_back((char)ctrl);
        if (has_continuation) {
            write_varint((uint64_t)(rec.ref_id >> 4), out_bytes);
        }
    }

    /* 5. Write contiguous Parameter Value Pool. */
    for (size_t p = 0; p < stream.param_pool.size(); ++p) {
        write_length_prefixed(stream.param_pool[p], out_bytes);
    }

    return true;
}

/*
 * Method: IRSerializer::deserialize
 *   Unpacks binary IR bytes into out_stream while validating every header,
 *   count, template sentinel sequence, back-reference, parameter total,
 *   and confirming zero trailing garbage bytes remain.
 */
bool IRSerializer::deserialize(const string& in_bytes,
                               DeduplicatedStream& out_stream,
                               string& out_error) {
    out_stream.clear();
    out_error.clear();

    /* 1. Verify 3-byte magic header. */
    if (in_bytes.size() < 3 ||
        in_bytes[0] != 'I' ||
        in_bytes[1] != 'R' ||
        in_bytes[2] != '\x01') {
        out_error = "Corrupted IR stream: invalid or missing magic header.";
        return false;
    }

    size_t cursor = 3;

    /* 2. Read and sanity-cap section counts against input size. */
    uint64_t num_templates64 = 0;
    uint64_t num_records64 = 0;
    uint64_t num_params64 = 0;

    if (!read_varint(in_bytes, cursor, num_templates64, out_error) ||
        !read_varint(in_bytes, cursor, num_records64, out_error) ||
        !read_varint(in_bytes, cursor, num_params64, out_error)) {
        return false;
    }

    /* Each entry occupies at least 1 byte in valid IR, so counts cannot exceed total size. */
    if (num_templates64 > (uint64_t)in_bytes.size() ||
        num_records64 > (uint64_t)in_bytes.size() ||
        num_params64 > (uint64_t)in_bytes.size()) {
        out_error = "Corrupted IR stream: declared section count exceeds buffer size.";
        return false;
    }

    const size_t num_templates = (size_t)num_templates64;
    const size_t num_records = (size_t)num_records64;
    const size_t num_params = (size_t)num_params64;

    /* 3. Read Template Dictionary and validate sentinel structure. */
    out_stream.templates.reserve(num_templates);
    out_stream.template_counts.reserve(num_templates);

    DynamicArray<size_t> slot_counts;
    slot_counts.reserve(num_templates);

    for (size_t t = 0; t < num_templates; ++t) {
        string tpl;
        if (!read_length_prefixed(in_bytes, cursor, tpl, out_error)) {
            out_stream.clear();
            return false;
        }
        size_t slots = 0;
        if (!validate_template_sentinels(tpl, slots, out_error)) {
            out_stream.clear();
            return false;
        }
        out_stream.templates.push_back(tpl);
        out_stream.template_counts.push_back(0);
        slot_counts.push_back(slots);
    }

    /* 4. Read Entry Descriptors and recompute stats & expected parameter count. */
    out_stream.records.reserve(num_records);
    out_stream.total_entries = num_records;

    DynamicArray<int> entry_template_ids;
    entry_template_ids.reserve(num_records);

    size_t expected_params = 0;
    const uint64_t max_upper = (uint64_t)(INT_MAX >> 4);

    for (size_t i = 0; i < num_records; ++i) {
        if (cursor >= in_bytes.size()) {
            out_stream.clear();
            out_error = "Corrupted IR stream: unexpected EOF in entry descriptors.";
            return false;
        }

        unsigned char ctrl = (unsigned char)in_bytes[cursor];
        ++cursor;

        const bool is_exact_dup = (ctrl & 0x80U) != 0;
        const LineEnding ending = (LineEnding)((ctrl >> 5) & 0x03U);
        const bool has_continuation = (ctrl & 0x10U) != 0;
        const int low_nibble = (int)(ctrl & 0x0FU);

        int ref_id = low_nibble;
        if (has_continuation) {
            uint64_t upper_bits = 0;
            if (!read_varint(in_bytes, cursor, upper_bits, out_error)) {
                out_stream.clear();
                return false;
            }
            if (upper_bits > max_upper) {
                out_stream.clear();
                out_error = "Corrupted IR stream: entry reference ID overflows int.";
                return false;
            }
            ref_id = (int)((upper_bits << 4) | (uint64_t)low_nibble);
        }

        if (is_exact_dup) {
            if ((size_t)ref_id >= i) {
                out_stream.clear();
                out_error = "Corrupted IR stream: exact-duplicate references future/invalid entry.";
                return false;
            }
            out_stream.exact_dup_count += 1;
            int tpl_id = entry_template_ids[(size_t)ref_id];
            out_stream.template_counts[(size_t)tpl_id] += 1;
            entry_template_ids.push_back(tpl_id);
        } else {
            if ((size_t)ref_id >= num_templates) {
                out_stream.clear();
                out_error = "Corrupted IR stream: template ID exceeds dictionary size.";
                return false;
            }
            if (out_stream.template_counts[(size_t)ref_id] > 0) {
                out_stream.template_repeat_count += 1;
            }
            out_stream.template_counts[(size_t)ref_id] += 1;
            entry_template_ids.push_back(ref_id);
            expected_params += slot_counts[(size_t)ref_id];
        }

        out_stream.records.push_back(DedupRecord(is_exact_dup, ref_id, ending));
    }

    /* Confirm parameter pool size matches the exact number of template slots. */
    if (expected_params != num_params) {
        out_stream.clear();
        out_error = "Corrupted IR stream: parameter count does not match template slots.";
        return false;
    }

    /* 5. Read contiguous Parameter Value Pool. */
    out_stream.param_pool.reserve(num_params);
    for (size_t p = 0; p < num_params; ++p) {
        string param_val;
        if (!read_length_prefixed(in_bytes, cursor, param_val, out_error)) {
            out_stream.clear();
            return false;
        }
        out_stream.param_pool.push_back(param_val);
    }

    /* Reject unexpected trailing unparsed bytes. */
    if (cursor != in_bytes.size()) {
        out_stream.clear();
        out_error = "Corrupted IR stream: unexpected trailing bytes after parameter pool.";
        return false;
    }

    return true;
}
