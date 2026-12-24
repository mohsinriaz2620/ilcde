/*
 * File: src/engine.cpp
 * Purpose:
 *   Implements CompressionEngine, CompressionStats, and DecompressionStats
 *   linking Phases 1, 2, and 3 into a complete lossless file compression
 *   and decompression utility (SRS FR-11, FR-12, FR-13, FR-14, NFR-02, NFR-07).
 *
 * Key Idea:
 *   - Empty input files (0 bytes, TC-07) produce a valid 48-byte .ilcde
 *     archive with ARCHIVE_FLAG_EMPTY_FILE set and restore cleanly to 0 bytes.
 *   - Decompression enforces two independent integrity gates:
 *       Gate 1: Header invariants + payload_crc32 before LZ77 runs.
 *       Gate 2: Exact original_size, entry_count (Intelligent mode), and
 *               original_crc32 before writing reconstructed bytes to disk.
 *   - Metrics follow SRS Section 9.3 strictly with transparent reporting.
 *
 * Complexity Summary:
 *   - Compression (Intelligent / Baseline): O(N) average/typical time, O(N) space
 *   - Decompression:                        O(N) time, O(N) space
 *   - Inspection:                           O(1) time
 */

#include "core/engine.hpp"

#include <chrono>
#include <iomanip>
#include <iostream>
#include <string>

#include "core/deduplicator.hpp"
#include "core/input_handler.hpp"
#include "core/ir_serializer.hpp"
#include "core/lz77.hpp"
#include "ds/dynamic_array.hpp"

using namespace std;
using namespace ilcde;

/*
 * Helper: compute_throughput_mb_s
 *   Converts bytes processed over elapsed_ms milliseconds into MB/s
 *   (using binary megabyte 1024 * 1024 bytes). Returns 0.0 if elapsed_ms <= 0.
 */
static double compute_throughput_mb_s(size_t bytes, double elapsed_ms) {
    if (elapsed_ms <= 0.0 || bytes == 0) {
        return 0.0;
    }
    double mb = (double)bytes / (1024.0 * 1024.0);
    double seconds = elapsed_ms / 1000.0;
    return mb / seconds;
}

/*
 * Helper: populate_derived_metrics
 *   Calculates Compression Ratio (CR), Space Saved (SS%), Deduplication Rate
 *   (DR%), and throughput (MB/s) using SRS Section 9.3 formulas.
 */
static void populate_derived_metrics(CompressionStats& stats) {
    if (stats.original_size > 0 && stats.archive_total_size > 0) {
        stats.compression_ratio =
            (double)stats.original_size / (double)stats.archive_total_size;
        stats.space_saved_pct =
            100.0 * ((double)stats.original_size - (double)stats.archive_total_size) /
            (double)stats.original_size;
    } else {
        stats.compression_ratio = 0.0;
        stats.space_saved_pct = 0.0;
    }

    if (stats.total_entries > 0) {
        double reduced = (double)stats.total_entries - (double)stats.unique_representations;
        stats.dedup_rate_pct = 100.0 * reduced / (double)stats.total_entries;
    } else {
        stats.dedup_rate_pct = 0.0;
    }

    stats.throughput_mb_s = compute_throughput_mb_s(stats.original_size, stats.elapsed_ms);
}

/* -------------------- CompressionStats Methods -------------------- */

CompressionStats::CompressionStats()
    : intelligent_mode(true),
      original_size(0),
      ir_size(0),
      compressed_payload_size(0),
      archive_total_size(0),
      total_entries(0),
      exact_dup_count(0),
      unique_templates(0),
      template_repeat_count(0),
      unique_representations(0),
      compression_ratio(0.0),
      space_saved_pct(0.0),
      dedup_rate_pct(0.0),
      elapsed_ms(0.0),
      throughput_mb_s(0.0),
      original_crc32(0),
      payload_crc32(0) {}

void CompressionStats::clear() {
    *this = CompressionStats();
}

/*
 * Method: CompressionStats::print_report
 *   Displays all SRS FR-12 statistics in a readable table via cout.
 */
void CompressionStats::print_report() const {
    cout << "=== Compression Statistics ===\n"
         << "  Mode:                 "
         << (intelligent_mode ? "Intelligent (Dedup + IR + LZ77)" : "Baseline (Raw LZ77)") << "\n"
         << "  Original size:        " << original_size << " B\n";
    if (intelligent_mode) {
        cout << "  IR size (pre-LZ77):   " << ir_size << " B\n";
    }
    cout << "  Compressed payload:   " << compressed_payload_size << " B\n"
         << "  Archive total size:   " << archive_total_size << " B (incl. 48 B header)\n"
         << "  Total log entries:    " << total_entries << "\n";
    if (intelligent_mode) {
        cout << "  Exact duplicates:     " << exact_dup_count << "\n"
             << "  Unique templates:     " << unique_templates << "\n"
             << "  Template repeats:     " << template_repeat_count << "\n"
             << "  Deduplication rate:   " << fixed << setprecision(2) << dedup_rate_pct << " %\n";
    }
    cout << "  Compression ratio:    " << fixed << setprecision(2) << compression_ratio << "x\n"
         << "  Space saved:          " << fixed << setprecision(2) << space_saved_pct << " %\n"
         << "  Execution time:       " << fixed << setprecision(3) << elapsed_ms << " ms\n"
         << "  Throughput:           " << fixed << setprecision(2) << throughput_mb_s << " MB/s\n"
         << "  Original CRC32:       0x" << hex << original_crc32 << dec << "\n"
         << "  Payload CRC32:        0x" << hex << payload_crc32 << dec << "\n";
}

/* -------------------- DecompressionStats Methods -------------------- */

DecompressionStats::DecompressionStats()
    : intelligent_mode(true),
      empty_file(false),
      archive_total_size(0),
      ir_size(0),
      restored_size(0),
      entry_count(0),
      elapsed_ms(0.0),
      throughput_mb_s(0.0),
      verified_crc32(0) {}

void DecompressionStats::clear() {
    *this = DecompressionStats();
}

/*
 * Method: DecompressionStats::print_report
 *   Displays decompression verification details and throughput via cout.
 */
void DecompressionStats::print_report() const {
    cout << "=== Decompression Statistics ===\n"
         << "  Mode:                 "
         << (intelligent_mode ? "Intelligent (Dedup + IR + LZ77)" : "Baseline (Raw LZ77)") << "\n"
         << "  Empty file:           " << (empty_file ? "yes" : "no") << "\n"
         << "  Archive size:         " << archive_total_size << " B\n"
         << "  Restored size:        " << restored_size << " B\n"
         << "  Entry count:          " << entry_count << "\n"
         << "  Verified CRC32:       0x" << hex << verified_crc32 << dec << " (OK)\n"
         << "  Decompression time:   " << fixed << setprecision(3) << elapsed_ms << " ms\n"
         << "  Throughput:           " << fixed << setprecision(2) << throughput_mb_s << " MB/s\n";
}

/* -------------------- CompressionEngine Methods -------------------- */

/*
 * Method: CompressionEngine::compress_file_intelligent
 *   Runs the full ILCDE pipeline from disk input file to .ilcde archive:
 *     1. Validate .log/.txt extension and read raw binary bytes.
 *     2. Compute original_crc32 and handle empty 0-byte input cleanly.
 *     3. Parse entries preserving exact line endings.
 *     4. Run PatternDeduplicator (exact dups + template dictionary).
 *     5. Serialize DeduplicatedStream to binary IR.
 *     6. Compress IR with LZ77Engine.
 *     7. Pack into 48-byte .ilcde container (dual CRC32) and write to disk.
 */
bool CompressionEngine::compress_file_intelligent(const string& input_path,
                                                  const string& output_path,
                                                  CompressionStats* out_stats,
                                                  string& out_error,
                                                  DeduplicatedStream* out_stream) {
    out_error.clear();
    if (out_stats != nullptr) {
        out_stats->clear();
        out_stats->intelligent_mode = true;
    }
    if (out_stream != nullptr) {
        out_stream->clear();
    }

    if (!InputHandler::has_supported_extension(input_path)) {
        out_error = "Unsupported file format (expected .log or .txt): " + input_path;
        return false;
    }

    string raw_bytes;
    if (!InputHandler::read_raw_bytes(input_path, raw_bytes, out_error)) {
        return false;
    }

    auto start_time = chrono::steady_clock::now();

    string archive_bytes;
    ArchiveHeader header;
    DeduplicatedStream local_stream;
    DeduplicatedStream& stream_ref = (out_stream != nullptr) ? *out_stream : local_stream;

    if (raw_bytes.empty()) {
        if (!BinaryFormat::pack_archive(true, 0, 0, 0, 0, "", archive_bytes, &header, out_error)) {
            return false;
        }
    } else {
        uint32_t original_crc = BinaryFormat::compute_crc32_str(raw_bytes);
        uint64_t original_size = (uint64_t)raw_bytes.size();

        DynamicArray<RawLogEntry> entries;
        InputHandler::parse_bytes_to_entries(raw_bytes, entries);
        uint64_t entry_count = (uint64_t)entries.size();

        /* Release raw_bytes early to lower peak memory usage. */
        string().swap(raw_bytes);

        PatternDeduplicator::deduplicate(entries, stream_ref);
        entries.clear();

        string ir_bytes;
        if (!IRSerializer::serialize(stream_ref, ir_bytes, out_error)) {
            return false;
        }
        uint64_t ir_size = (uint64_t)ir_bytes.size();
        const size_t exact_dup_count = stream_ref.exact_dup_count;
        const size_t unique_templates = stream_ref.templates.size();
        const size_t template_repeat_count = stream_ref.template_repeat_count;

        /* Release stream early when caller does not need template details. */
        if (out_stream == nullptr) {
            stream_ref.clear();
        }

        string compressed_payload;
        LZ77Engine::compress(ir_bytes, compressed_payload);
        string().swap(ir_bytes);

        if (!BinaryFormat::pack_archive(true,
                                        original_size,
                                        entry_count,
                                        ir_size,
                                        original_crc,
                                        compressed_payload,
                                        archive_bytes,
                                        &header,
                                        out_error)) {
            return false;
        }

        if (out_stats != nullptr) {
            out_stats->exact_dup_count = exact_dup_count;
            out_stats->unique_templates = unique_templates;
            out_stats->template_repeat_count = template_repeat_count;
            out_stats->unique_representations = unique_templates;
        }
    }

    if (!InputHandler::write_raw_bytes(output_path, archive_bytes, out_error)) {
        return false;
    }

    auto end_time = chrono::steady_clock::now();
    double elapsed_ms = chrono::duration<double, milli>(end_time - start_time).count();

    if (out_stats != nullptr) {
        out_stats->intelligent_mode = true;
        out_stats->original_size = (size_t)header.original_size;
        out_stats->ir_size = (size_t)header.ir_size;
        out_stats->compressed_payload_size = (size_t)header.compressed_size;
        out_stats->archive_total_size = archive_bytes.size();
        out_stats->total_entries = (size_t)header.entry_count;
        out_stats->elapsed_ms = elapsed_ms;
        out_stats->original_crc32 = header.original_crc32;
        out_stats->payload_crc32 = header.payload_crc32;
        populate_derived_metrics(*out_stats);
    }

    return true;
}

/*
 * Method: CompressionEngine::compress_file_baseline
 *   Compresses input_path directly with LZ77Engine (skipping preprocessing,
 *   deduplication, and IR serialization) and packs into a Baseline .ilcde
 *   archive so Phase 4 can measure the exact contribution of deduplication.
 */
bool CompressionEngine::compress_file_baseline(const string& input_path,
                                               const string& output_path,
                                               CompressionStats* out_stats,
                                               string& out_error) {
    out_error.clear();
    if (out_stats != nullptr) {
        out_stats->clear();
        out_stats->intelligent_mode = false;
    }

    if (!InputHandler::has_supported_extension(input_path)) {
        out_error = "Unsupported file format (expected .log or .txt): " + input_path;
        return false;
    }

    string raw_bytes;
    if (!InputHandler::read_raw_bytes(input_path, raw_bytes, out_error)) {
        return false;
    }

    auto start_time = chrono::steady_clock::now();

    string archive_bytes;
    ArchiveHeader header;

    if (raw_bytes.empty()) {
        if (!BinaryFormat::pack_archive(false, 0, 0, 0, 0, "", archive_bytes, &header, out_error)) {
            return false;
        }
    } else {
        uint32_t original_crc = BinaryFormat::compute_crc32_str(raw_bytes);
        uint64_t original_size = (uint64_t)raw_bytes.size();
        uint64_t entry_count = (uint64_t)InputHandler::count_lines(raw_bytes);

        string compressed_payload;
        LZ77Engine::compress(raw_bytes, compressed_payload);
        string().swap(raw_bytes);

        if (!BinaryFormat::pack_archive(false,
                                        original_size,
                                        entry_count,
                                        original_size,
                                        original_crc,
                                        compressed_payload,
                                        archive_bytes,
                                        &header,
                                        out_error)) {
            return false;
        }
    }

    if (!InputHandler::write_raw_bytes(output_path, archive_bytes, out_error)) {
        return false;
    }

    auto end_time = chrono::steady_clock::now();
    double elapsed_ms = chrono::duration<double, milli>(end_time - start_time).count();

    if (out_stats != nullptr) {
        out_stats->intelligent_mode = false;
        out_stats->original_size = (size_t)header.original_size;
        out_stats->ir_size = (size_t)header.ir_size;
        out_stats->compressed_payload_size = (size_t)header.compressed_size;
        out_stats->archive_total_size = archive_bytes.size();
        out_stats->total_entries = (size_t)header.entry_count;
        out_stats->exact_dup_count = 0;
        out_stats->unique_templates = 0;
        out_stats->template_repeat_count = 0;
        out_stats->unique_representations = (size_t)header.entry_count;
        out_stats->elapsed_ms = elapsed_ms;
        out_stats->original_crc32 = header.original_crc32;
        out_stats->payload_crc32 = header.payload_crc32;
        populate_derived_metrics(*out_stats);
    }

    return true;
}

/*
 * Method: CompressionEngine::decompress_file
 *   Reconstructs the exact original log file from an .ilcde archive:
 *     1. Read archive bytes and verify header + payload_crc32 (Gate 1).
 *     2. Handle empty-file archives directly.
 *     3. Decode according to mode flag (Intelligent vs Baseline).
 *     4. Verify restored byte count, entry count (Intelligent mode), and
 *        original_crc32 (Gate 2) BEFORE writing output_path.
 */
bool CompressionEngine::decompress_file(const string& archive_path,
                                        const string& output_path,
                                        DecompressionStats* out_stats,
                                        string& out_error) {
    out_error.clear();
    if (out_stats != nullptr) {
        out_stats->clear();
    }

    string archive_bytes;
    if (!InputHandler::read_raw_bytes(archive_path, archive_bytes, out_error)) {
        return false;
    }

    auto start_time = chrono::steady_clock::now();

    /* Gate 1: validate header invariants, exact payload length, and payload CRC32. */
    ArchiveHeader header;
    string compressed_payload;
    if (!BinaryFormat::unpack_archive(archive_bytes, header, compressed_payload, out_error)) {
        return false;
    }
    const size_t archive_total_size = archive_bytes.size();
    string().swap(archive_bytes);

    string restored_bytes;

    if (!header.is_empty_file()) {
        if (header.is_intelligent_mode()) {
            string ir_bytes;
            if (!LZ77Engine::decompress(compressed_payload, (size_t)header.ir_size, ir_bytes, out_error)) {
                return false;
            }
            string().swap(compressed_payload);

            DeduplicatedStream stream;
            if (!IRSerializer::deserialize(ir_bytes, stream, out_error)) {
                return false;
            }
            string().swap(ir_bytes);

            DynamicArray<RawLogEntry> entries;
            if (!PatternDeduplicator::expand_to_entries(stream, entries, out_error)) {
                return false;
            }
            stream.clear();

            if ((uint64_t)entries.size() != header.entry_count) {
                out_error = "Corrupted archive: reconstructed entry count does not match header.";
                return false;
            }

            restored_bytes = InputHandler::entries_to_bytes(entries);
        } else {
            if (!LZ77Engine::decompress(compressed_payload, (size_t)header.original_size, restored_bytes, out_error)) {
                return false;
            }
            string().swap(compressed_payload);
        }
    }

    /* Gate 2: verify exact original byte size and original CRC32 before writing. */
    if ((uint64_t)restored_bytes.size() != header.original_size) {
        out_error = "Integrity failure: restored byte size does not match original_size.";
        return false;
    }

    uint32_t restored_crc = BinaryFormat::compute_crc32_str(restored_bytes);
    if (restored_crc != header.original_crc32) {
        out_error = "Integrity failure: restored original CRC32 mismatch.";
        return false;
    }

    if (!InputHandler::write_raw_bytes(output_path, restored_bytes, out_error)) {
        return false;
    }

    auto end_time = chrono::steady_clock::now();
    double elapsed_ms = chrono::duration<double, milli>(end_time - start_time).count();

    if (out_stats != nullptr) {
        out_stats->intelligent_mode = header.is_intelligent_mode();
        out_stats->empty_file = header.is_empty_file();
        out_stats->archive_total_size = archive_total_size;
        out_stats->ir_size = (size_t)header.ir_size;
        out_stats->restored_size = restored_bytes.size();
        out_stats->entry_count = (size_t)header.entry_count;
        out_stats->elapsed_ms = elapsed_ms;
        out_stats->throughput_mb_s = compute_throughput_mb_s(restored_bytes.size(), elapsed_ms);
        out_stats->verified_crc32 = restored_crc;
    }

    return true;
}

/*
 * Method: CompressionEngine::inspect_archive
 *   Delegates header-only reading and file-size validation to BinaryFormat.
 */
bool CompressionEngine::inspect_archive(const string& archive_path,
                                        ArchiveHeader& out_header,
                                        string& out_error) {
    return BinaryFormat::read_header_only(archive_path, out_header, out_error);
}

/*
 * Method: CompressionEngine::verify_files_byte_equal
 *   Reads both files in strict binary mode and checks identical size and bytes.
 */
bool CompressionEngine::verify_files_byte_equal(const string& path_a,
                                                const string& path_b,
                                                bool& out_equal,
                                                string& out_error) {
    out_equal = false;
    out_error.clear();

    string bytes_a;
    string bytes_b;
    if (!InputHandler::read_raw_bytes(path_a, bytes_a, out_error)) {
        return false;
    }
    if (!InputHandler::read_raw_bytes(path_b, bytes_b, out_error)) {
        return false;
    }

    out_equal = (bytes_a.size() == bytes_b.size() && bytes_a == bytes_b);
    return true;
}
