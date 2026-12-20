/*
 * File: tests/test_phase3.cpp
 * Purpose:
 *   Unit test suite for Phase 3 compression, binary container, and
 *   orchestration modules.
 *   Tests Phase 3.1 (LZ77Engine), Phase 3.2 (.ilcde BinaryFormat + CRC32),
 *   and Phase 3.3 (CompressionEngine end-to-end orchestrator):
 *     - Empty, 1-byte, 8-literal/9-literal group boundaries, binary bytes,
 *       and overlapping RLE matches (length > offset)
 *     - High-entropy incompressible data overhead bound (<= 13%, SRS TC-04)
 *     - Multi-window (~111 KB, ~3.4x 32 KB window) wrap-around stability
 *     - Compound Phase 2 IR + Phase 3.1 LZ77 compression metrics & round-trip
 *     - Malformed/corrupted LZ77 stream rejection checks
 *     - Official IEEE 802.3 CRC32 test vectors & single-bit flip detection
 *     - 48-byte .ilcde container packing/unpacking (Intelligent/Baseline/Empty)
 *     - Header-only disk inspection & comprehensive corruption rejection (TC-06)
 *     - Full IR + LZ77 + .ilcde disk container round-trip with dual CRC32
 *     - Engine Intelligent vs Baseline multi-template benchmark & byte proof
 *     - Engine empty file (TC-07), unique log (TC-04), and special chars (TC-09)
 *     - Engine Gate-1/Gate-2 corruption & extension error safety (NFR-07)
 *
 * Note:
 *   Written with ZERO templates (uses concrete TestFunc function pointers)
 *   per the global coding style rules in AGENTS.md.
 */

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>

#include "core/binary_format.hpp"
#include "core/deduplicator.hpp"
#include "core/engine.hpp"
#include "core/input_handler.hpp"
#include "core/ir_serializer.hpp"
#include "core/lz77.hpp"
#include "core/types.hpp"

using namespace std;
using namespace ilcde;

namespace {

int g_total_assertions = 0;
int g_failed_assertions = 0;

/*
 * Function: check
 *   Tracks one assertion result and logs failures with source line info.
 */
void check(bool condition, const char* expr, int line) {
    ++g_total_assertions;
    if (!condition) {
        ++g_failed_assertions;
        cerr << "  [FAIL] line " << line << ": " << expr << '\n';
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

/* Concrete function pointer type for test suites (no templates). */
using TestFunc = void (*)();

/*
 * Function: run_suite
 *   Executes one named test suite, records runtime in ms, and prints summary.
 */
bool run_suite(const char* name, TestFunc fn) {
    const int before_asserts = g_total_assertions;
    const int before_fails = g_failed_assertions;
    const auto start = chrono::steady_clock::now();

    fn();

    const auto end = chrono::steady_clock::now();
    const double ms = chrono::duration<double, milli>(end - start).count();
    const int ran = g_total_assertions - before_asserts;
    const int fails = g_failed_assertions - before_fails;

    cout << (fails == 0 ? "[PASS] " : "[FAIL] ") << name
         << " (" << (ran - fails) << "/" << ran << " assertions, "
         << ms << " ms)\n";
    return fails == 0;
}

/*
 * Test Suite: test_lz77_basic_and_overlapping_rle
 *   Checks empty input, 1-byte input, 8- and 9-literal group boundaries,
 *   arbitrary binary bytes (0x00 and 0xFF), overlapping RLE runs (10,000 'A's),
 *   and repeating 4-byte patterns.
 */
void test_lz77_basic_and_overlapping_rle() {
    string compressed;
    string restored;
    string err;
    LZ77Stats stats;

    /* 1. Empty string */
    LZ77Engine::compress("", compressed, &stats);
    CHECK(compressed.empty());
    CHECK(stats.input_bytes == 0 && stats.output_bytes == 0);
    CHECK(LZ77Engine::decompress(compressed, 0, restored, err));
    CHECK(restored.empty());

    /* 2. Single byte */
    LZ77Engine::compress("Z", compressed, &stats);
    CHECK(compressed.size() == 2); /* 1 flag byte + 1 literal */
    CHECK(stats.literal_count == 1 && stats.match_count == 0);
    CHECK(LZ77Engine::decompress(compressed, 1, restored, err));
    CHECK(restored == "Z");

    /* 3. Exact 8-literal group and 9-literal group boundary */
    const string eight_lit = "ABCDEFGH";
    LZ77Engine::compress(eight_lit, compressed, &stats);
    CHECK(compressed.size() == 9);
    CHECK(LZ77Engine::decompress(compressed, eight_lit.size(), restored, err));
    CHECK(restored == eight_lit);

    const string nine_lit = "ABCDEFGHI";
    LZ77Engine::compress(nine_lit, compressed, &stats);
    CHECK(compressed.size() == 11);
    CHECK(LZ77Engine::decompress(compressed, nine_lit.size(), restored, err));
    CHECK(restored == nine_lit);

    /* 4. Binary bytes including '\0' and '\xFF' */
    string binary_data;
    for (int i = 0; i < 256; ++i) {
        binary_data.push_back((char)(unsigned char)i);
    }
    binary_data.append(binary_data); /* second identical 256-byte block */
    LZ77Engine::compress(binary_data, compressed, &stats);
    CHECK(compressed.size() < binary_data.size());
    CHECK(LZ77Engine::decompress(compressed, binary_data.size(), restored, err));
    CHECK(restored.size() == binary_data.size());
    CHECK(restored == binary_data);

    /* 5. Overlapping RLE run: 10,000 identical 'A' characters */
    const string rle(10000, 'A');
    LZ77Engine::compress(rle, compressed, &stats);
    CHECK(stats.match_count > 0);
    CHECK(compressed.size() < 300);
    CHECK(LZ77Engine::decompress(compressed, rle.size(), restored, err));
    CHECK(restored == rle);

    /* 6. Repeating 4-byte pattern spanning overlapping window copies */
    string pat;
    for (int i = 0; i < 1000; ++i) {
        pat += "WXYZ";
    }
    LZ77Engine::compress(pat, compressed, &stats);
    CHECK(compressed.size() < 200);
    CHECK(LZ77Engine::decompress(compressed, pat.size(), restored, err));
    CHECK(restored == pat);
}

/*
 * Test Suite: test_lz77_incompressible_overhead_bound
 *   Compresses 16,384 deterministic pseudo-random bytes (SRS TC-04) and
 *   confirms lossless reconstruction plus worst-case expansion <= 13%.
 */
void test_lz77_incompressible_overhead_bound() {
    string random_data;
    random_data.reserve(16384);
    uint64_t rng = 0x9E3779B97F4A7C15ULL;
    for (int i = 0; i < 16384; ++i) {
        rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
        random_data.push_back((char)(unsigned char)((rng >> 32) & 0xFFU));
    }

    string compressed;
    LZ77Stats stats;
    LZ77Engine::compress(random_data, compressed, &stats);

    const double overhead_pct =
        100.0 * ((double)compressed.size() - (double)random_data.size()) / (double)random_data.size();
    cout << "    [INFO] 16 KB incompressible data: raw=" << random_data.size()
         << " B -> LZ77=" << compressed.size()
         << " B (overhead=" << overhead_pct << "%)\n";
    CHECK(overhead_pct <= 13.0);

    string restored;
    string err;
    CHECK(LZ77Engine::decompress(compressed, random_data.size(), restored, err));
    CHECK(restored == random_data);
}

/*
 * Test Suite: test_lz77_multi_window_large_stream
 *   Builds a ~125 KB mixed payload spanning ~4 sliding windows (4 x 32 KB)
 *   to verify far matches, hash-chain wrap-around safety, and throughput.
 */
void test_lz77_multi_window_large_stream() {
    string big;
    big.reserve(130000);

    uint64_t rng = 0x123456789ABCDEF0ULL;
    string unique_mid;
    unique_mid.reserve(30000);
    for (int i = 0; i < 30000; ++i) {
        rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
        unique_mid.push_back((char)('!' + (int)((rng >> 40) % 90)));
    }

    /* Repeated block separated by 30 KB forces near-window-edge matches. */
    string anchor_block;
    for (int i = 0; i < 20; ++i) {
        anchor_block += "[2026-12-20 17:51:59] ERROR Database connection pool exhausted on shard 04\r\n";
    }

    big.append(anchor_block);
    big.append(unique_mid);
    big.append(anchor_block);

    /* Append another ~90 KB of recurring log patterns to wrap prev[] multiple times. */
    for (int i = 0; i < 1200; ++i) {
        big += "[17:52:" + (i % 60 < 10 ? string("0") : string("")) + to_string(i % 60) +
               "] INFO Request completed for user " + to_string(1000 + (i % 25)) +
               " from 192.168.1." + to_string(1 + (i % 10)) + "\n";
    }

    string compressed;
    LZ77Stats stats;
    const auto t0 = chrono::steady_clock::now();
    LZ77Engine::compress(big, compressed, &stats);
    const auto t1 = chrono::steady_clock::now();

    double comp_ms = chrono::duration<double, milli>(t1 - t0).count();
    cout << "    [INFO] Multi-window (" << big.size() << " B) -> LZ77="
         << compressed.size() << " B in " << comp_ms << " ms\n";
    CHECK(compressed.size() < big.size() / 2);

    string restored;
    string err;
    CHECK(LZ77Engine::decompress(compressed, big.size(), restored, err));
    CHECK(restored.size() == big.size());
    CHECK(restored == big);
}

/*
 * Test Suite: test_lz77_with_phase2_ir_pipeline
 *   Runs 200 repetitive log entries through Phase 2 (Dedup + IRSerializer)
 *   and Phase 3.1 (LZ77Engine), comparing Raw vs Raw+LZ77 vs IR vs IR+LZ77.
 */
void test_lz77_with_phase2_ir_pipeline() {
    DynamicArray<RawLogEntry> logs;
    for (int i = 0; i < 200; ++i) {
        string sec = (i % 60 < 10 ? "0" : "") + to_string(i % 60);
        logs.push_back(RawLogEntry("[10:01:" + sec + "] ERROR Connection timeout at server 192.168.1." +
                                   to_string(1 + (i % 20)) + " req=" + to_string(1000 + i), LE_LF));
    }

    string raw_bytes = InputHandler::entries_to_bytes(logs);
    string baseline_lz77;
    LZ77Engine::compress(raw_bytes, baseline_lz77);

    DeduplicatedStream stream;
    PatternDeduplicator::deduplicate(logs, stream);
    string ir_bytes;
    string err;
    CHECK(IRSerializer::serialize(stream, ir_bytes, err));

    string intelligent_lz77;
    LZ77Engine::compress(ir_bytes, intelligent_lz77);

    cout << "    [INFO] 200-line log: Raw=" << raw_bytes.size()
         << " B | Baseline(Raw+LZ77)=" << baseline_lz77.size()
         << " B | IR=" << ir_bytes.size()
         << " B | Intelligent(IR+LZ77)=" << intelligent_lz77.size() << " B\n";

    CHECK(ir_bytes.size() < raw_bytes.size());
    CHECK(intelligent_lz77.size() < ir_bytes.size());

    /* Verify full round-trip back to original raw bytes. */
    string decoded_ir;
    CHECK(LZ77Engine::decompress(intelligent_lz77, ir_bytes.size(), decoded_ir, err));
    CHECK(decoded_ir == ir_bytes);

    DeduplicatedStream decoded_stream;
    CHECK(IRSerializer::deserialize(decoded_ir, decoded_stream, err));

    DynamicArray<RawLogEntry> rebuilt_entries;
    CHECK(PatternDeduplicator::expand_to_entries(decoded_stream, rebuilt_entries, err));
    CHECK(InputHandler::entries_to_bytes(rebuilt_entries) == raw_bytes);
}

/*
 * Test Suite: test_lz77_corruption_detection
 *   Confirms LZ77Engine::decompress rejects empty/size mismatches, dangling
 *   flag bytes, truncated match tokens, out-of-bounds offsets, output size
 *   overflows, token-aligned truncation, and non-zero trailing flag bits.
 */
void test_lz77_corruption_detection() {
    string out;
    string err;

    /* Non-empty payload with expected size 0 */
    string non_empty = "\x00" "A";
    non_empty.clear();
    non_empty.push_back('\x00');
    non_empty.push_back('A');
    CHECK(!LZ77Engine::decompress(non_empty, 0, out, err));
    CHECK(!err.empty());

    /* Empty payload with expected size > 0 */
    CHECK(!LZ77Engine::decompress("", 5, out, err));
    CHECK(!err.empty());

    /* Dangling flag byte */
    string dangling;
    dangling.push_back('\x00');
    CHECK(!LZ77Engine::decompress(dangling, 1, out, err));

    /* Truncated match token (flag bit 0 = match, only 2 bytes follow) */
    string trunc_match;
    trunc_match.push_back('\x01');
    trunc_match.push_back('\x00');
    trunc_match.push_back('\x00');
    CHECK(!LZ77Engine::decompress(trunc_match, 10, out, err));

    /* Invalid back-reference offset (offset=1 when output is empty) */
    string bad_offset;
    bad_offset.push_back('\x01');
    bad_offset.push_back('\x00');
    bad_offset.push_back('\x00');
    bad_offset.push_back('\x00');
    CHECK(!LZ77Engine::decompress(bad_offset, 10, out, err));

    /* Output size overflow (2 literals when expected size is 1) */
    string overflow;
    overflow.push_back('\x00');
    overflow.push_back('A');
    overflow.push_back('B');
    CHECK(!LZ77Engine::decompress(overflow, 1, out, err));

    /* Token-boundary truncation (1 literal decoded when expected size is 2) */
    string short_stream;
    short_stream.push_back('\x00');
    short_stream.push_back('A');
    CHECK(!LZ77Engine::decompress(short_stream, 2, out, err));

    /* Non-zero unused flag bit after last literal */
    string bad_pad;
    bad_pad.push_back('\x02'); /* bit 0 = literal 'A', bit 1 = match with no bytes */
    bad_pad.push_back('A');
    CHECK(!LZ77Engine::decompress(bad_pad, 1, out, err));
}

/*
 * Test Suite: test_crc32_standard_vectors
 *   Verifies BinaryFormat::compute_crc32 against standard IEEE 802.3 test
 *   vectors, binary bytes, and single-bit flip sensitivity.
 */
void test_crc32_standard_vectors() {
    CHECK(BinaryFormat::compute_crc32_str("") == 0x00000000U);
    CHECK(BinaryFormat::compute_crc32_str("123456789") == 0xCBF43926U);
    CHECK(BinaryFormat::compute_crc32_str("The quick brown fox jumps over the lazy dog") == 0x414FA339U);

    string base = "ILCDE checksum check";
    string flipped = base;
    flipped[5] = (char)(flipped[5] ^ 0x01);
    CHECK(BinaryFormat::compute_crc32_str(base) != BinaryFormat::compute_crc32_str(flipped));

    string bin;
    bin.push_back('\x00');
    bin.push_back('\x7F');
    bin.push_back('\xFF');
    CHECK(BinaryFormat::compute_crc32_str(bin) != 0);
}

/*
 * Test Suite: test_binary_format_modes_and_header_io
 *   Tests Intelligent-mode, Baseline-mode, and 0-byte empty-file archive
 *   packing/unpacking, exact 48-byte little-endian header layout, and
 *   disk-based read_header_only inspection.
 */
void test_binary_format_modes_and_header_io() {
    string archive;
    string payload;
    string err;
    ArchiveHeader packed_hdr;
    ArchiveHeader unpacked_hdr;

    /* 1. Empty-file archive (TC-07) */
    CHECK(BinaryFormat::pack_archive(true, 0, 0, 0, 0, "", archive, &packed_hdr, err));
    CHECK(archive.size() == ARCHIVE_HEADER_SIZE);
    CHECK(archive.substr(0, 4) == "ILCD");
    CHECK(packed_hdr.is_empty_file());
    CHECK(packed_hdr.is_intelligent_mode());
    CHECK(BinaryFormat::unpack_archive(archive, unpacked_hdr, payload, err));
    CHECK(unpacked_hdr.is_empty_file() && payload.empty());

    /* 2. Intelligent-mode archive */
    const string fake_comp = "compressed_payload_bytes";
    const uint32_t orig_crc = BinaryFormat::compute_crc32_str("original raw log");
    CHECK(BinaryFormat::pack_archive(true, 1000, 25, 400, orig_crc, fake_comp, archive, &packed_hdr, err));
    CHECK(archive.size() == ARCHIVE_HEADER_SIZE + fake_comp.size());
    CHECK(packed_hdr.version == ARCHIVE_VERSION);
    CHECK(packed_hdr.is_intelligent_mode());
    CHECK(!packed_hdr.is_empty_file());
    CHECK(packed_hdr.compressed_size == fake_comp.size());
    CHECK(packed_hdr.payload_crc32 == BinaryFormat::compute_crc32_str(fake_comp));

    CHECK(BinaryFormat::unpack_archive(archive, unpacked_hdr, payload, err));
    CHECK(unpacked_hdr.original_size == 1000);
    CHECK(unpacked_hdr.entry_count == 25);
    CHECK(unpacked_hdr.ir_size == 400);
    CHECK(unpacked_hdr.original_crc32 == orig_crc);
    CHECK(payload == fake_comp);

    /* 3. Baseline-mode archive & disk read_header_only */
    CHECK(BinaryFormat::pack_archive(false, 500, 10, 500, 0x11223344U, fake_comp, archive, &packed_hdr, err));
    CHECK(!packed_hdr.is_intelligent_mode());

    const string path = "bin/tmp_p32_hdr.ilcde";
    CHECK(InputHandler::write_raw_bytes(path, archive, err));
    CHECK(BinaryFormat::read_header_only(path, unpacked_hdr, err));
    CHECK(!unpacked_hdr.is_intelligent_mode());
    CHECK(unpacked_hdr.original_size == 500);
    CHECK(unpacked_hdr.entry_count == 10);
    CHECK(unpacked_hdr.original_crc32 == 0x11223344U);
    CHECK(unpacked_hdr.compressed_size == fake_comp.size());

    remove(path.c_str());
}

/*
 * Test Suite: test_binary_format_corruption_rejection
 *   Verifies that corrupted or tampered .ilcde archives are rejected across
 *   all header invariants, length checks, and payload CRC32 checks (TC-06).
 */
void test_binary_format_corruption_rejection() {
    string archive;
    string payload;
    string err;
    ArchiveHeader hdr;

    const string valid_payload = "sample_lz77_payload";
    CHECK(BinaryFormat::pack_archive(true, 128, 4, 80, 0xAABBCCDDU, valid_payload, archive, nullptr, err));

    /* Smaller than 48-byte header */
    CHECK(!BinaryFormat::unpack_archive(archive.substr(0, 20), hdr, payload, err));

    /* Bad magic */
    string bad = archive;
    bad[0] = 'X';
    CHECK(!BinaryFormat::unpack_archive(bad, hdr, payload, err));

    /* Unsupported version (0 and 2) */
    bad = archive;
    bad[4] = 0;
    CHECK(!BinaryFormat::unpack_archive(bad, hdr, payload, err));
    bad[4] = 2;
    CHECK(!BinaryFormat::unpack_archive(bad, hdr, payload, err));

    /* Unknown flag bit (0x80) */
    bad = archive;
    bad[5] = (char)(bad[5] | 0x80);
    CHECK(!BinaryFormat::unpack_archive(bad, hdr, payload, err));

    /* Non-zero reserved byte */
    bad = archive;
    bad[6] = 1;
    CHECK(!BinaryFormat::unpack_archive(bad, hdr, payload, err));

    /* Empty-file flag set with non-zero metadata */
    bad = archive;
    bad[5] = (char)(ARCHIVE_FLAG_INTELLIGENT | ARCHIVE_FLAG_EMPTY_FILE);
    CHECK(!BinaryFormat::unpack_archive(bad, hdr, payload, err));

    /* entry_count == 0 on non-empty archive */
    bad = archive;
    for (int i = 16; i < 24; ++i) {
        bad[(size_t)i] = 0;
    }
    CHECK(!BinaryFormat::unpack_archive(bad, hdr, payload, err));

    /* entry_count > original_size */
    bad = archive;
    bad[16] = (char)200; /* 200 entries > 128 original_size */
    CHECK(!BinaryFormat::unpack_archive(bad, hdr, payload, err));

    /* Truncated payload */
    CHECK(!BinaryFormat::unpack_archive(archive.substr(0, archive.size() - 1), hdr, payload, err));

    /* Trailing extra byte */
    bad = archive;
    bad.push_back('\x99');
    CHECK(!BinaryFormat::unpack_archive(bad, hdr, payload, err));

    /* Single-bit flip in compressed payload triggers payload_crc32 failure */
    bad = archive;
    bad[ARCHIVE_HEADER_SIZE + 3] = (char)(bad[ARCHIVE_HEADER_SIZE + 3] ^ 0x01);
    CHECK(!BinaryFormat::unpack_archive(bad, hdr, payload, err));
    CHECK(!err.empty());

    /* Truncated disk file rejected by read_header_only */
    const string path = "bin/tmp_p32_trunc.ilcde";
    CHECK(InputHandler::write_raw_bytes(path, archive.substr(0, archive.size() - 2), err));
    CHECK(!BinaryFormat::read_header_only(path, hdr, err));
    CHECK(!BinaryFormat::read_header_only("bin/no_such_archive_999.ilcde", hdr, err));
    remove(path.c_str());

    /* Packing empty file with non-empty payload must fail */
    string dummy;
    CHECK(!BinaryFormat::pack_archive(true, 0, 0, 0, 0, "x", dummy, nullptr, err));
}

/*
 * Test Suite: test_phase3_ir_lz77_container_roundtrip
 *   Full disk round-trip combining InputHandler, PatternDeduplicator,
 *   IRSerializer, LZ77Engine, and BinaryFormat (.ilcde with dual CRC32).
 */
void test_phase3_ir_lz77_container_roundtrip() {
    DynamicArray<RawLogEntry> logs;
    for (int i = 0; i < 60; ++i) {
        string sec = (i < 10 ? "0" : "") + to_string(i);
        logs.push_back(RawLogEntry("[17:57:" + sec + "] WARN Retry on host 10.0.0." +
                                   to_string(1 + (i % 8)) + " attempt=" + to_string(i % 4), LE_CRLF));
    }
    logs.push_back(RawLogEntry("literal {IP} sentinel=\x1F end", LE_NONE));

    string original_bytes = InputHandler::entries_to_bytes(logs);
    uint32_t original_crc = BinaryFormat::compute_crc32_str(original_bytes);

    DeduplicatedStream stream;
    PatternDeduplicator::deduplicate(logs, stream);

    string ir_bytes;
    string err;
    CHECK(IRSerializer::serialize(stream, ir_bytes, err));

    string lz77_bytes;
    LZ77Engine::compress(ir_bytes, lz77_bytes);

    string archive_bytes;
    ArchiveHeader packed_hdr;
    CHECK(BinaryFormat::pack_archive(true,
                                     (uint64_t)original_bytes.size(),
                                     (uint64_t)logs.size(),
                                     (uint64_t)ir_bytes.size(),
                                     original_crc,
                                     lz77_bytes,
                                     archive_bytes,
                                     &packed_hdr,
                                     err));

    const string path = "bin/tmp_p32_e2e.ilcde";
    CHECK(InputHandler::write_raw_bytes(path, archive_bytes, err));

    string read_back_archive;
    CHECK(InputHandler::read_raw_bytes(path, read_back_archive, err));

    ArchiveHeader unpacked_hdr;
    string unpacked_payload;
    CHECK(BinaryFormat::unpack_archive(read_back_archive, unpacked_hdr, unpacked_payload, err));

    string decoded_ir;
    CHECK(LZ77Engine::decompress(unpacked_payload, (size_t)unpacked_hdr.ir_size, decoded_ir, err));

    DeduplicatedStream decoded_stream;
    CHECK(IRSerializer::deserialize(decoded_ir, decoded_stream, err));

    DynamicArray<RawLogEntry> rebuilt_entries;
    CHECK(PatternDeduplicator::expand_to_entries(decoded_stream, rebuilt_entries, err));

    string rebuilt_bytes = InputHandler::entries_to_bytes(rebuilt_entries);
    CHECK(rebuilt_bytes.size() == (size_t)unpacked_hdr.original_size);
    CHECK(BinaryFormat::compute_crc32_str(rebuilt_bytes) == unpacked_hdr.original_crc32);
    CHECK(rebuilt_bytes == original_bytes);

    remove(path.c_str());
}

/*
 * Test Suite: test_engine_intelligent_vs_baseline_repetitive
 *   Compresses a 1,000-line multi-template repetitive log with exact
 *   duplicates through BOTH Intelligent and Baseline engine modes, verifies
 *   metrics (CR, SS%, DR%), header inspection, and byte-exact restoration.
 */
void test_engine_intelligent_vs_baseline_repetitive() {
    const string path_in = "bin/tmp_p33_rep.log";
    const string path_intel = "bin/tmp_p33_intel.ilcde";
    const string path_base = "bin/tmp_p33_base.ilcde";
    const string path_out_intel = "bin/tmp_p33_out_intel.log";
    const string path_out_base = "bin/tmp_p33_out_base.log";

    string content;
    content.reserve(80000);
    for (int i = 0; i < 1000; ++i) {
        string sec = (i % 60 < 10 ? "0" : "") + to_string(i % 60);
        int mod = i % 5;
        if (mod == 0) {
            content += "[10:01:" + sec + "] ERROR Connection timeout at server 192.168.1." +
                       to_string(10 + (i % 15)) + "\r\n";
        } else if (mod == 1) {
            content += "User " + to_string(100 + (i % 20)) + " logged in from 10.0.0." +
                       to_string(1 + (i % 8)) + "\n";
        } else if (mod == 2) {
            content += "[10:00:00] INFO Healthcheck OK on cluster primary node\r\n";
        } else if (mod == 3) {
            content += "2026-12-20T18:03:24Z WARN Retry count=" + to_string(i % 4) +
                       " addr=0xCAFE host=172.16.0." + to_string(1 + (i % 6)) + "\n";
        } else {
            content += "Connection established with user " + to_string(200 + (i % 10)) + "\r\n";
        }
    }

    string err;
    CHECK(InputHandler::write_raw_bytes(path_in, content, err));

    CompressionStats intel_stats;
    DeduplicatedStream stream;
    CHECK(CompressionEngine::compress_file_intelligent(path_in, path_intel, &intel_stats, err, &stream));
    CHECK(intel_stats.intelligent_mode);
    CHECK(intel_stats.original_size == content.size());
    CHECK(intel_stats.total_entries == 1000);
    CHECK(intel_stats.unique_templates == 5);
    CHECK(intel_stats.exact_dup_count + intel_stats.template_repeat_count == 995);
    CHECK(intel_stats.dedup_rate_pct > 99.0);
    CHECK(intel_stats.compression_ratio > 1.0);
    CHECK(intel_stats.space_saved_pct > 0.0);
    CHECK(stream.templates.size() == 5);

    CompressionStats base_stats;
    CHECK(CompressionEngine::compress_file_baseline(path_in, path_base, &base_stats, err));
    CHECK(!base_stats.intelligent_mode);
    CHECK(base_stats.original_size == content.size());
    CHECK(base_stats.dedup_rate_pct == 0.0);

    cout << "    [INFO] 1000-line mixed log: Raw=" << intel_stats.original_size
         << " B | Baseline=" << base_stats.archive_total_size
         << " B (" << base_stats.compression_ratio << "x)"
         << " | Intelligent=" << intel_stats.archive_total_size
         << " B (" << intel_stats.compression_ratio << "x, DR="
         << intel_stats.dedup_rate_pct << "%)\n";

    /* Header inspection check */
    ArchiveHeader hdr;
    CHECK(CompressionEngine::inspect_archive(path_intel, hdr, err));
    CHECK(hdr.is_intelligent_mode());
    CHECK(hdr.original_size == content.size());
    CHECK(hdr.entry_count == 1000);

    /* Decompress both and verify byte-exact equality */
    DecompressionStats d_intel;
    DecompressionStats d_base;
    CHECK(CompressionEngine::decompress_file(path_intel, path_out_intel, &d_intel, err));
    CHECK(CompressionEngine::decompress_file(path_base, path_out_base, &d_base, err));
    CHECK(d_intel.restored_size == content.size());
    CHECK(d_base.restored_size == content.size());
    CHECK(d_intel.verified_crc32 == intel_stats.original_crc32);
    CHECK(d_base.verified_crc32 == base_stats.original_crc32);

    bool eq_intel = false;
    bool eq_base = false;
    CHECK(CompressionEngine::verify_files_byte_equal(path_in, path_out_intel, eq_intel, err) && eq_intel);
    CHECK(CompressionEngine::verify_files_byte_equal(path_in, path_out_base, eq_base, err) && eq_base);

    remove(path_in.c_str());
    remove(path_intel.c_str());
    remove(path_base.c_str());
    remove(path_out_intel.c_str());
    remove(path_out_base.c_str());
}

/*
 * Test Suite: test_engine_unique_and_empty_files
 *   Tests 0-byte empty file (TC-07) and a mostly unique log file (TC-04)
 *   through both Intelligent and Baseline modes.
 */
void test_engine_unique_and_empty_files() {
    string err;

    /* 1. Empty file (TC-07) */
    const string empty_in = "bin/tmp_p33_empty.log";
    const string empty_intel = "bin/tmp_p33_empty_i.ilcde";
    const string empty_base = "bin/tmp_p33_empty_b.ilcde";
    const string empty_out_i = "bin/tmp_p33_empty_oi.log";
    const string empty_out_b = "bin/tmp_p33_empty_ob.log";

    CHECK(InputHandler::write_raw_bytes(empty_in, "", err));

    CompressionStats ci, cb;
    CHECK(CompressionEngine::compress_file_intelligent(empty_in, empty_intel, &ci, err));
    CHECK(CompressionEngine::compress_file_baseline(empty_in, empty_base, &cb, err));
    CHECK(ci.original_size == 0 && ci.archive_total_size == ARCHIVE_HEADER_SIZE);
    CHECK(cb.original_size == 0 && cb.archive_total_size == ARCHIVE_HEADER_SIZE);

    DecompressionStats di, db;
    CHECK(CompressionEngine::decompress_file(empty_intel, empty_out_i, &di, err));
    CHECK(CompressionEngine::decompress_file(empty_base, empty_out_b, &db, err));
    CHECK(di.empty_file && di.restored_size == 0);
    CHECK(db.empty_file && db.restored_size == 0);

    bool eq = false;
    CHECK(CompressionEngine::verify_files_byte_equal(empty_in, empty_out_i, eq, err) && eq);
    CHECK(CompressionEngine::verify_files_byte_equal(empty_in, empty_out_b, eq, err) && eq);

    remove(empty_in.c_str());
    remove(empty_intel.c_str());
    remove(empty_base.c_str());
    remove(empty_out_i.c_str());
    remove(empty_out_b.c_str());

    /* 2. Mostly unique text log (TC-04) */
    const string uniq_in = "bin/tmp_p33_uniq.txt";
    const string uniq_arc = "bin/tmp_p33_uniq.ilcde";
    const string uniq_out = "bin/tmp_p33_uniq_out.txt";

    string uniq_content;
    uint64_t rng = 0xDEADBEEFCAFE1234ULL;
    for (int i = 0; i < 120; ++i) {
        uniq_content += "msg_";
        for (int c = 0; c < 48; ++c) {
            rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
            uniq_content.push_back((char)('a' + (int)((rng >> 40) % 26)));
        }
        uniq_content.push_back('\n');
    }

    CHECK(InputHandler::write_raw_bytes(uniq_in, uniq_content, err));
    CHECK(CompressionEngine::compress_file_intelligent(uniq_in, uniq_arc, &ci, err));
    CHECK(ci.unique_templates == 120);
    CHECK(CompressionEngine::decompress_file(uniq_arc, uniq_out, &di, err));
    CHECK(CompressionEngine::verify_files_byte_equal(uniq_in, uniq_out, eq, err) && eq);

    remove(uniq_in.c_str());
    remove(uniq_arc.c_str());
    remove(uniq_out.c_str());
}

/*
 * Test Suite: test_engine_special_chars_and_mixed_endings
 *   Verifies lossless disk round-trip across mixed CRLF/LF/CR/NONE endings,
 *   blank lines, literal "{IP}", raw 0x1F, embedded '\0', and UTF-8 (TC-09).
 */
void test_engine_special_chars_and_mixed_endings() {
    const string path_in = "bin/tmp_p33_special.log";
    const string path_arc_i = "bin/tmp_p33_sp_i.ilcde";
    const string path_arc_b = "bin/tmp_p33_sp_b.ilcde";
    const string path_out_i = "bin/tmp_p33_sp_oi.log";
    const string path_out_b = "bin/tmp_p33_sp_ob.log";

    string data;
    data += "[10:01:00] ERROR Connection timeout at server 192.168.1.10\r\n";
    data += "\r\n";
    data += "literal {IP} {TIME} {UUID} utf8=\xC3\xA9 sep=";
    data.push_back(SENTINEL_CHAR);
    data += " nul=";
    data.push_back('\0');
    data += "\r";
    data += "last line with no newline 99\nsecond\r\nfinal_no_nl";

    string err;
    CHECK(InputHandler::write_raw_bytes(path_in, data, err));
    CHECK(CompressionEngine::compress_file_intelligent(path_in, path_arc_i, nullptr, err));
    CHECK(CompressionEngine::compress_file_baseline(path_in, path_arc_b, nullptr, err));
    CHECK(CompressionEngine::decompress_file(path_arc_i, path_out_i, nullptr, err));
    CHECK(CompressionEngine::decompress_file(path_arc_b, path_out_b, nullptr, err));

    bool eq = false;
    CHECK(CompressionEngine::verify_files_byte_equal(path_in, path_out_i, eq, err) && eq);
    CHECK(CompressionEngine::verify_files_byte_equal(path_in, path_out_b, eq, err) && eq);

    remove(path_in.c_str());
    remove(path_arc_i.c_str());
    remove(path_arc_b.c_str());
    remove(path_out_i.c_str());
    remove(path_out_b.c_str());
}

/*
 * Test Suite: test_engine_error_and_corruption_handling
 *   Confirms extension validation, missing file handling, Gate-1 payload CRC32
 *   rejection, and Gate-2 original CRC32 rejection (ensuring no corrupted
 *   output file is ever written to disk per NFR-07).
 */
void test_engine_error_and_corruption_handling() {
    string err;
    const string path_in = "bin/tmp_p33_err_in.log";
    const string path_arc = "bin/tmp_p33_err.ilcde";
    const string path_bad_out = "bin/tmp_p33_must_not_exist.log";
    remove(path_bad_out.c_str());

    /* Unsupported extension & missing files */
    CHECK(!CompressionEngine::compress_file_intelligent("bin/bad.csv", path_arc, nullptr, err));
    CHECK(!CompressionEngine::compress_file_baseline("bin/bad.bin", path_arc, nullptr, err));
    CHECK(!CompressionEngine::compress_file_intelligent("bin/missing_999.log", path_arc, nullptr, err));
    CHECK(!CompressionEngine::decompress_file("bin/missing_999.ilcde", path_bad_out, nullptr, err));

    /* Create valid archive */
    CHECK(InputHandler::write_raw_bytes(path_in, "User 101 logged in from 192.168.1.5\n", err));
    CHECK(CompressionEngine::compress_file_intelligent(path_in, path_arc, nullptr, err));

    string arc_bytes;
    CHECK(InputHandler::read_raw_bytes(path_arc, arc_bytes, err));

    /* Gate 1 failure: flip a bit inside compressed payload */
    string bad_payload = arc_bytes;
    bad_payload[ARCHIVE_HEADER_SIZE] = (char)(bad_payload[ARCHIVE_HEADER_SIZE] ^ 0x01);
    const string path_bad_arc = "bin/tmp_p33_bad.ilcde";
    CHECK(InputHandler::write_raw_bytes(path_bad_arc, bad_payload, err));
    CHECK(!CompressionEngine::decompress_file(path_bad_arc, path_bad_out, nullptr, err));
    /* Ensure output file was never created */
    string probe;
    CHECK(!InputHandler::read_raw_bytes(path_bad_out, probe, err));

    /* Gate 2 failure: tamper original_crc32 while keeping valid payload_crc32 */
    string bad_orig_crc = arc_bytes;
    bad_orig_crc[40] = (char)(bad_orig_crc[40] ^ 0xFF);
    CHECK(InputHandler::write_raw_bytes(path_bad_arc, bad_orig_crc, err));
    CHECK(!CompressionEngine::decompress_file(path_bad_arc, path_bad_out, nullptr, err));
    CHECK(!InputHandler::read_raw_bytes(path_bad_out, probe, err));

    remove(path_in.c_str());
    remove(path_arc.c_str());
    remove(path_bad_arc.c_str());
    remove(path_bad_out.c_str());
}

}  // namespace

/*
 * Function: main
 *   Executes all Phase 3.1, Phase 3.2, and Phase 3.3 unit/integration test
 *   suites and exits 0 only if every assertion passes.
 */
int main() {
    cout << "=== ILCDE Phase 3 (3.1 + 3.2 + 3.3) Unit & Integration Suite ===\n";
    bool all_ok = true;
    all_ok &= run_suite("P3.1 Basic Inputs & Overlapping RLE (FR-09)", test_lz77_basic_and_overlapping_rle);
    all_ok &= run_suite("P3.1 Incompressible Overhead Bound (TC-04)", test_lz77_incompressible_overhead_bound);
    all_ok &= run_suite("P3.1 Multi-Window (~111 KB) Wrap-Around (NFR-01)", test_lz77_multi_window_large_stream);
    all_ok &= run_suite("P3.1 Phase 2 IR + LZ77 Compound Pipeline", test_lz77_with_phase2_ir_pipeline);
    all_ok &= run_suite("P3.1 Corruption & Bounds Rejection Checks", test_lz77_corruption_detection);
    all_ok &= run_suite("P3.2 IEEE 802.3 CRC32 Standard Vectors", test_crc32_standard_vectors);
    all_ok &= run_suite("P3.2 BinaryFormat Modes & Header-Only I/O (FR-10)", test_binary_format_modes_and_header_io);
    all_ok &= run_suite("P3.2 BinaryFormat Corruption Rejection (TC-06)", test_binary_format_corruption_rejection);
    all_ok &= run_suite("P3.2 Full IR + LZ77 + .ilcde Container Round-Trip", test_phase3_ir_lz77_container_roundtrip);
    all_ok &= run_suite("P3.3 Engine Intelligent vs Baseline (FR-11..13)", test_engine_intelligent_vs_baseline_repetitive);
    all_ok &= run_suite("P3.3 Engine Empty (TC-07) & Unique (TC-04) Files", test_engine_unique_and_empty_files);
    all_ok &= run_suite("P3.3 Engine Special Chars & Mixed Endings (TC-09)", test_engine_special_chars_and_mixed_endings);
    all_ok &= run_suite("P3.3 Engine Error & Gate-1/Gate-2 Safety (NFR-07)", test_engine_error_and_corruption_handling);

    cout << "----------------------------------------------------------------\n"
         << "Total assertions: " << g_total_assertions
         << ", Failed: " << g_failed_assertions << '\n';
    return all_ok ? 0 : 1;
}
