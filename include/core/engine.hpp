/*
 * File: include/core/engine.hpp
 * Purpose:
 *   Declares the CompressionEngine orchestrator and stats structs that wire
 *   together InputHandler, Preprocessor, PatternDeduplicator, IRSerializer,
 *   LZ77Engine, and BinaryFormat into complete Intelligent and Baseline
 *   compression/decompression pipelines (SRS FR-11, FR-12, FR-13, FR-14,
 *   NFR-02, NFR-07).
 *
 * Pipeline Modes:
 *   - Intelligent Mode: Input -> Dedup -> IR -> LZ77 -> .ilcde (dual CRC32)
 *   - Baseline Mode:    Input -> Raw LZ77 -> .ilcde (dual CRC32)
 *   - Decompress Mode:  Auto-detects mode from header, verifies payload CRC32
 *                       before unpacking and original CRC32 before writing.
 *
 * Complexity Summary:
 *   - compress_file_intelligent: O(N) average time, O(N) space
 *   - compress_file_baseline:    O(N) typical time, O(N) space
 *   - decompress_file:           O(N) time, O(N) space
 *   - inspect_archive:           O(1) time (reads 48-byte header + size check)
 */

#ifndef ILCDE_CORE_ENGINE_HPP
#define ILCDE_CORE_ENGINE_HPP

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>

#include "core/binary_format.hpp"
#include "core/types.hpp"

namespace ilcde {

using namespace std;

/*
 * Struct: CompressionStats
 *   Stores all metrics required by SRS FR-12, FR-13, and Section 9.3:
 *     - Compression Ratio (CR) = original_size / archive_total_size
 *     - Space Saving (SS%)     = ((original_size - archive_total_size) / original_size) * 100
 *     - Deduplication Rate     = ((E - R) / E) * 100
 *       Counting convention (documented per SRS Section 9.3.C):
 *         E = total_entries
 *         R = unique_templates in Intelligent mode
 *             (so E - R == exact_dup_count + template_repeat_count);
 *         R = total_entries in Baseline mode (no deduplication, DR = 0%).
 *     - Throughput (MB/s)      = (original_size / 1048576.0) / (elapsed_ms / 1000.0)
 */
struct CompressionStats {
    bool intelligent_mode;
    size_t original_size;
    size_t ir_size;
    size_t compressed_payload_size;
    size_t archive_total_size;
    size_t total_entries;
    size_t exact_dup_count;
    size_t unique_templates;
    size_t template_repeat_count;
    size_t unique_representations;
    double compression_ratio;
    double space_saved_pct;
    double dedup_rate_pct;
    double elapsed_ms;
    double throughput_mb_s;
    uint32_t original_crc32;
    uint32_t payload_crc32;

    /* Default constructor: zeroes every metric field. */
    CompressionStats();

    /* Resets all fields to default zero values. */
    void clear();

    /* Prints a formatted compression summary report via cout. */
    void print_report() const;
};

/*
 * Struct: DecompressionStats
 *   Records archive metadata, verified CRC32 checksum, and timing metrics
 *   produced by CompressionEngine::decompress_file.
 */
struct DecompressionStats {
    bool intelligent_mode;
    bool empty_file;
    size_t archive_total_size;
    size_t ir_size;
    size_t restored_size;
    size_t entry_count;
    double elapsed_ms;
    double throughput_mb_s;
    uint32_t verified_crc32;

    /* Default constructor: zeroes every metric field. */
    DecompressionStats();

    /* Resets all fields to default zero values. */
    void clear();

    /* Prints a formatted decompression summary report via cout. */
    void print_report() const;
};

/*
 * Class: CompressionEngine
 *   Concrete high-level facade (no templates) coordinating the full ILCDE
 *   file compression, baseline compression, decompression, archive inspection,
 *   and byte-for-byte verification workflows.
 */
class CompressionEngine {
public:
    /*
     * Method: compress_file_intelligent
     *   Compresses input_path (.log/.txt) using the full intelligent pipeline:
     *   InputHandler -> PatternDeduplicator -> IRSerializer -> LZ77Engine
     *   -> BinaryFormat (.ilcde). Optionally fills out_stats and out_stream
     *   (useful for displaying top recurring templates without re-running).
     */
    static bool compress_file_intelligent(const string& input_path,
                                          const string& output_path,
                                          CompressionStats* out_stats,
                                          string& out_error,
                                          DeduplicatedStream* out_stream = nullptr);

    /*
     * Method: compress_file_baseline
     *   Compresses input_path (.log/.txt) using raw LZ77 without pattern
     *   deduplication or IR serialization, enabling side-by-side comparison
     *   against Intelligent mode (SRS FR-13, UC-04).
     */
    static bool compress_file_baseline(const string& input_path,
                                       const string& output_path,
                                       CompressionStats* out_stats,
                                       string& out_error);

    /*
     * Method: decompress_file
     *   Reads an .ilcde archive, auto-detects Intelligent vs Baseline mode,
     *   validates payload_crc32 before unpacking and original_size +
     *   original_crc32 before writing output_path. Never silently writes
     *   corrupted output (SRS FR-11, NFR-02, NFR-07).
     */
    static bool decompress_file(const string& archive_path,
                                const string& output_path,
                                DecompressionStats* out_stats,
                                string& out_error);

    /*
     * Method: inspect_archive
     *   Validates and retrieves the 48-byte ArchiveHeader of archive_path
     *   without decompressing its payload.
     */
    static bool inspect_archive(const string& archive_path,
                                ArchiveHeader& out_header,
                                string& out_error);

    /*
     * Method: verify_files_byte_equal
     *   Reads both files in binary mode and sets out_equal to true iff their
     *   byte lengths and contents match identically (SRS NFR-02, Sec 9.3.E).
     */
    static bool verify_files_byte_equal(const string& path_a,
                                        const string& path_b,
                                        bool& out_equal,
                                        string& out_error);
};

}  // namespace ilcde

#endif  // ILCDE_CORE_ENGINE_HPP
