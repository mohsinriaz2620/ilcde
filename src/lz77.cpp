/*
 * File: src/lz77.cpp
 * Purpose:
 *   Implements LZ77Engine using a 32 KB trigram hash-chain sliding window
 *   and 8-item flag-bitmask token framing (SRS FR-09, NFR-01, TC-04,
 *   Section 6.2.A).
 *
 * Key Idea:
 *   During compression, at each position pos we ALWAYS search the hash
 *   chain head[hash_trigram(pos)] BEFORE inserting pos into head/prev.
 *   Because prev[] is indexed modulo 32768, stopping as soon as
 *   (pos - cand) > 32768 ensures we never follow a stale overwritten slot.
 *   Matches are emitted as 3 bytes (offset-1 in little-endian + length-3),
 *   and literals as 1 byte, grouped under a 1-byte bitmask for up to 8 items.
 *
 * Complexity Summary:
 *   - compress:   O(N) typical (bounded by LZ77_MAX_CHAIN = 64 steps/byte)
 *   - decompress: O(expected_uncompressed_size)
 *   - Space:      O(LZ77_WINDOW_SIZE) for head[] and prev[]
 */

#include "core/lz77.hpp"

#include <cstdint>
#include <iostream>
#include <string>

#include "ds/dynamic_array.hpp"

using namespace std;
using namespace ilcde;

/*
 * Helper: hash_trigram
 *   Computes a fast 15-bit hash (0..32767) from the 3 consecutive bytes
 *   starting at pos so candidate match positions can be looked up in O(1).
 */
static size_t hash_trigram(const string& data, size_t pos) {
    size_t b0 = (size_t)(unsigned char)data[pos];
    size_t b1 = (size_t)(unsigned char)data[pos + 1];
    size_t b2 = (size_t)(unsigned char)data[pos + 2];
    return ((b0 << 10) ^ (b1 << 5) ^ b2) & (LZ77_WINDOW_SIZE - 1);
}

/*
 * Helper: insert_trigram
 *   Inserts position 'pos' at the head of its trigram hash chain.
 *   Stores the previous head in the circular prev[pos % 32768] slot.
 *   Callers must search before inserting so a position never points to itself.
 */
static void insert_trigram(const string& data,
                           size_t pos,
                           DynamicArray<int64_t>& head,
                           DynamicArray<int64_t>& prev) {
    size_t h = hash_trigram(data, pos);
    size_t slot = pos & (LZ77_WINDOW_SIZE - 1);
    prev[slot] = head[h];
    head[h] = (int64_t)pos;
}

/*
 * Helper: find_best_match
 *   Walks the trigram hash chain starting from head[hash_trigram(pos)]
 *   to find the longest match within the last 32 KB window (up to 258 bytes).
 *   Stops immediately if a candidate falls outside LZ77_WINDOW_SIZE or if
 *   LZ77_MAX_CHAIN candidates have been inspected.
 */
static void find_best_match(const string& data,
                            size_t pos,
                            const DynamicArray<int64_t>& head,
                            const DynamicArray<int64_t>& prev,
                            size_t& out_best_offset,
                            size_t& out_best_len) {
    out_best_offset = 0;
    out_best_len = 0;

    const size_t n = data.size();
    if (pos + LZ77_MIN_MATCH > n) {
        return;
    }

    size_t max_len = n - pos;
    if (max_len > LZ77_MAX_MATCH) {
        max_len = LZ77_MAX_MATCH;
    }

    size_t h = hash_trigram(data, pos);
    int64_t cand = head[h];
    size_t steps = 0;

    while (cand >= 0 && steps < LZ77_MAX_CHAIN) {
        size_t cand_pos = (size_t)cand;
        if (cand_pos >= pos) {
            break;
        }
        size_t dist = pos - cand_pos;
        if (dist > LZ77_WINDOW_SIZE) {
            /* Stop before reading prev[] to avoid stale ring-buffer entries. */
            break;
        }

        /* Quick reject: check the byte at current best_len before full compare. */
        if (out_best_len == 0 ||
            (out_best_len < max_len &&
             data[cand_pos + out_best_len] == data[pos + out_best_len])) {
            size_t len = 0;
            while (len < max_len && data[cand_pos + len] == data[pos + len]) {
                ++len;
            }
            if (len >= LZ77_MIN_MATCH && len > out_best_len) {
                out_best_len = len;
                out_best_offset = dist;
                if (out_best_len == max_len) {
                    break;
                }
            }
        }

        cand = prev[cand_pos & (LZ77_WINDOW_SIZE - 1)];
        ++steps;
    }
}

/*
 * Method: LZ77Engine::compress
 *   Compresses in_raw using hash-chain LZ77 with 8-item flag-bitmask groups:
 *     - Reserves 1 flag byte slot at the start of each group of up to 8 tokens.
 *     - Searches for a match >= 3 bytes BEFORE inserting pos into head/prev.
 *     - Writes 3-byte match (bit=1) or 1-byte literal (bit=0).
 *     - Patches the group's flag byte when 8 items fill or input finishes.
 */
void LZ77Engine::compress(const string& in_raw,
                          string& out_compressed,
                          LZ77Stats* out_stats) {
    out_compressed.clear();
    if (out_stats != nullptr) {
        out_stats->clear();
        out_stats->input_bytes = in_raw.size();
    }

    const size_t n = in_raw.size();
    if (n == 0) {
        return;
    }

    /* Allocate 32 KB hash-table heads and circular previous-position links. */
    DynamicArray<int64_t> head(LZ77_WINDOW_SIZE, -1);
    DynamicArray<int64_t> prev(LZ77_WINDOW_SIZE, -1);

    out_compressed.reserve(n + (n / 8) + 16);

    size_t pos = 0;
    size_t flag_pos = 0;
    unsigned char flag_byte = 0;
    int bit_idx = 0;

    while (pos < n) {
        if (bit_idx == 0) {
            flag_pos = out_compressed.size();
            flag_byte = 0;
            out_compressed.push_back('\0');
        }

        size_t best_offset = 0;
        size_t best_len = 0;
        if (pos + LZ77_MIN_MATCH <= n) {
            find_best_match(in_raw, pos, head, prev, best_offset, best_len);
        }

        if (best_len >= LZ77_MIN_MATCH) {
            /* Mark this slot as a match (bit = 1) and emit 3 compact bytes. */
            flag_byte = (unsigned char)(flag_byte | (1U << bit_idx));

            uint16_t coded_offset = (uint16_t)(best_offset - 1);
            uint8_t coded_length = (uint8_t)(best_len - LZ77_MIN_MATCH);

            out_compressed.push_back((char)(coded_offset & 0xFFU));
            out_compressed.push_back((char)((coded_offset >> 8) & 0xFFU));
            out_compressed.push_back((char)coded_length);

            if (out_stats != nullptr) {
                out_stats->match_count += 1;
            }

            /* Insert every trigram covered by the match so future matches find them. */
            for (size_t k = 0; k < best_len; ++k) {
                size_t ins_pos = pos + k;
                if (ins_pos + LZ77_MIN_MATCH <= n) {
                    insert_trigram(in_raw, ins_pos, head, prev);
                }
            }
            pos += best_len;
        } else {
            /* Leave slot bit as 0 and emit 1 literal byte. */
            out_compressed.push_back(in_raw[pos]);

            if (out_stats != nullptr) {
                out_stats->literal_count += 1;
            }

            if (pos + LZ77_MIN_MATCH <= n) {
                insert_trigram(in_raw, pos, head, prev);
            }
            pos += 1;
        }

        ++bit_idx;
        if (bit_idx == 8) {
            out_compressed[flag_pos] = (char)flag_byte;
            bit_idx = 0;
        }
    }

    /* Flush the final partial group's flag byte. */
    if (bit_idx > 0) {
        out_compressed[flag_pos] = (char)flag_byte;
    }

    if (out_stats != nullptr) {
        out_stats->output_bytes = out_compressed.size();
    }
}

/*
 * Method: LZ77Engine::decompress
 *   Reverses 8-item flag-bitmask framing into out_decompressed with strict
 *   bounds checks on input tokens, back-reference offsets, padding bits,
 *   and final uncompressed length. Copies match bytes one at a time so
 *   overlapping RLE matches (length > offset) expand accurately.
 */
bool LZ77Engine::decompress(const string& in_compressed,
                            size_t expected_uncompressed_size,
                            string& out_decompressed,
                            string& out_error) {
    out_decompressed.clear();
    out_error.clear();

    if (expected_uncompressed_size == 0) {
        if (!in_compressed.empty()) {
            out_error = "Corrupted LZ77 stream: expected empty payload for size 0.";
            return false;
        }
        return true;
    }

    if (in_compressed.empty()) {
        out_error = "Corrupted LZ77 stream: compressed payload is unexpectedly empty.";
        return false;
    }

    out_decompressed.reserve(expected_uncompressed_size);

    size_t cursor = 0;
    const size_t total = in_compressed.size();

    while (cursor < total) {
        unsigned char flags = (unsigned char)in_compressed[cursor];
        ++cursor;

        /* A flag byte with no following token bytes is always truncated. */
        if (cursor >= total) {
            out_decompressed.clear();
            out_error = "Corrupted LZ77 stream: dangling flag byte at end of input.";
            return false;
        }

        for (int bit = 0; bit < 8; ++bit) {
            if (cursor == total) {
                /* Unused flag bits after the last token must all be zero. */
                if ((flags >> bit) != 0) {
                    out_decompressed.clear();
                    out_error = "Corrupted LZ77 stream: truncated token or non-zero padding bits.";
                    return false;
                }
                break;
            }

            if ((flags & (1U << bit)) == 0) {
                /* Literal byte token. */
                if (out_decompressed.size() + 1 > expected_uncompressed_size) {
                    out_decompressed.clear();
                    out_error = "Corrupted LZ77 stream: decompressed output exceeds expected size.";
                    return false;
                }
                out_decompressed.push_back(in_compressed[cursor]);
                ++cursor;
            } else {
                /* 3-byte match token: uint16_t(offset - 1) LE + uint8_t(len - 3). */
                if (cursor + 3 > total) {
                    out_decompressed.clear();
                    out_error = "Corrupted LZ77 stream: truncated match reference.";
                    return false;
                }

                unsigned char lo = (unsigned char)in_compressed[cursor];
                unsigned char hi = (unsigned char)in_compressed[cursor + 1];
                unsigned char len_byte = (unsigned char)in_compressed[cursor + 2];
                cursor += 3;

                size_t offset = (size_t)((unsigned int)lo | ((unsigned int)hi << 8)) + 1;
                size_t length = (size_t)len_byte + LZ77_MIN_MATCH;

                if (offset > out_decompressed.size()) {
                    out_decompressed.clear();
                    out_error = "Corrupted LZ77 stream: match offset points before start of output.";
                    return false;
                }
                if (out_decompressed.size() + length > expected_uncompressed_size) {
                    out_decompressed.clear();
                    out_error = "Corrupted LZ77 stream: match expansion exceeds expected size.";
                    return false;
                }

                /* Byte-by-byte copy handles overlapping matches (length > offset). */
                for (size_t k = 0; k < length; ++k) {
                    size_t src_idx = out_decompressed.size() - offset;
                    out_decompressed.push_back(out_decompressed[src_idx]);
                }
            }
        }
    }

    if (out_decompressed.size() != expected_uncompressed_size) {
        out_decompressed.clear();
        out_error = "Corrupted LZ77 stream: final output size does not match expected size.";
        return false;
    }

    return true;
}
