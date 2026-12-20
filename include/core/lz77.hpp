/*
 * File: include/core/lz77.hpp
 * Purpose:
 *   Declares the LZ77Engine module implementing lossless dictionary-based
 *   sliding-window compression and decompression (SRS FR-09, NFR-01, TC-04,
 *   Section 6.2.A).
 *
 * Key Idea:
 *   1. Uses a 32 KB sliding window (LZ77_WINDOW_SIZE = 32768) with match
 *      lengths from 3 to 258 bytes.
 *   2. Accelerates match searching using a 3-byte trigram hash chain
 *      (head[] and circular prev[] arrays, bounded to LZ77_MAX_CHAIN steps)
 *      so throughput stays near O(N) instead of O(N * window_size).
 *   3. Encodes tokens in groups of 8 preceded by a 1-byte bitmask:
 *        - bit == 0: 1-byte literal
 *        - bit == 1: 3-byte match (uint16_t(offset - 1) LE + uint8_t(len - 3))
 *      This caps worst-case incompressible expansion at 12.5% (TC-04)
 *      instead of 300% naive triple expansion.
 *
 * Complexity Summary:
 *   - compress:   O(N * LZ77_MAX_CHAIN) worst-case, near O(N) typical
 *   - decompress: O(output_bytes)
 *   - Space:      O(LZ77_WINDOW_SIZE) auxiliary hash tables
 */

#ifndef ILCDE_CORE_LZ77_HPP
#define ILCDE_CORE_LZ77_HPP

#include <cstddef>
#include <iostream>
#include <string>

namespace ilcde {

using namespace std;

/* Sliding-window and framing constants for ILCDE's LZ77 engine. */
const size_t LZ77_WINDOW_SIZE = 32768;
const size_t LZ77_MIN_MATCH = 3;
const size_t LZ77_MAX_MATCH = 258;
const size_t LZ77_MAX_CHAIN = 64;

/*
 * Struct: LZ77Stats
 *   Collects basic compression counters for diagnostics, benchmarking,
 *   and live demonstrations.
 */
struct LZ77Stats {
    size_t input_bytes;
    size_t output_bytes;
    size_t literal_count;
    size_t match_count;

    /* Default constructor: initializes all counters to zero. */
    LZ77Stats()
        : input_bytes(0),
          output_bytes(0),
          literal_count(0),
          match_count(0) {}

    /* Resets all counters to zero. */
    void clear() {
        input_bytes = 0;
        output_bytes = 0;
        literal_count = 0;
        match_count = 0;
    }

    /* Prints a readable summary of LZ77 compression counts via cout. */
    void print_summary() const {
        cout << "LZ77Stats { input=" << input_bytes
             << " B, output=" << output_bytes
             << " B, literals=" << literal_count
             << ", matches=" << match_count << " }\n";
    }
};

/*
 * Class: LZ77Engine
 *   Concrete utility class (no templates) providing lossless compression
 *   and strictly validated decompression using 8-item flag-bitmask framing.
 */
class LZ77Engine {
public:
    /*
     * Method: compress
     *   Compresses in_raw using a 32 KB sliding window accelerated by 3-byte
     *   trigram hash chains and writes the flag-framed byte stream to
     *   out_compressed. If out_stats is non-null, populates byte/token counts.
     */
    static void compress(const string& in_raw,
                         string& out_compressed,
                         LZ77Stats* out_stats = nullptr);

    /*
     * Method: decompress
     *   Decompresses in_compressed back into out_decompressed, validating
     *   every flag byte, match offset, output size bound, and non-zero
     *   padding bits. Supports overlapping RLE matches (length > offset).
     *   Returns false with a clear message in out_error on corruption.
     */
    static bool decompress(const string& in_compressed,
                           size_t expected_uncompressed_size,
                           string& out_decompressed,
                           string& out_error);
};

}  // namespace ilcde

#endif  // ILCDE_CORE_LZ77_HPP
