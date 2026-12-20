/*
 * File: include/core/binary_format.hpp
 * Purpose:
 *   Declares the ArchiveHeader struct and BinaryFormat module implementing
 *   the custom 48-byte little-endian .ilcde compressed file container and
 *   dual IEEE 802.3 CRC32 integrity checks (SRS FR-10, FR-14, NFR-07,
 *   TC-06, Section 7.3).
 *
 * Fixed 48-Byte Header Layout (all multi-byte integers little-endian):
 *   0x00 (4 B): magic           - ASCII "ILCD" (0x49 0x4C 0x43 0x44)
 *   0x04 (1 B): version         - Format version (0x01)
 *   0x05 (1 B): flags           - Bit 0: Intelligent mode, Bit 1: Empty file
 *   0x06 (2 B): reserved        - Zero-padded (0x0000)
 *   0x08 (8 B): original_size   - Exact byte length of original input log
 *   0x10 (8 B): entry_count     - Total number of log entries (lines)
 *   0x18 (8 B): ir_size         - Uncompressed IR size (or raw size in Baseline)
 *   0x20 (8 B): compressed_size - Byte length of compressed payload following
 *   0x28 (4 B): original_crc32  - IEEE CRC32 of original raw input bytes
 *   0x2C (4 B): payload_crc32   - IEEE CRC32 of compressed payload bytes
 *   0x30 (N B): payload         - Compressed payload bytes
 *
 * Complexity Summary:
 *   - compute_crc32:    O(N) time, O(1) extra space (256-entry table)
 *   - pack / unpack:    O(N) time, O(N) space
 *   - read_header_only: O(1) time (reads only first 48 bytes + size check)
 */

#ifndef ILCDE_CORE_BINARY_FORMAT_HPP
#define ILCDE_CORE_BINARY_FORMAT_HPP

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>

namespace ilcde {

using namespace std;

/* Container format constants matching docs/ARCHITECTURE.md Section 5. */
const size_t ARCHIVE_HEADER_SIZE = 48;
const uint8_t ARCHIVE_VERSION = 1;
const uint8_t ARCHIVE_FLAG_INTELLIGENT = 0x01;
const uint8_t ARCHIVE_FLAG_EMPTY_FILE = 0x02;

/*
 * Struct: ArchiveHeader
 *   In-memory representation of the 48-byte .ilcde container header.
 *   Stores all metadata required for independent decompression and
 *   corruption detection without reading external sidecar files.
 */
struct ArchiveHeader {
    uint8_t version;
    uint8_t flags;
    uint16_t reserved;
    uint64_t original_size;
    uint64_t entry_count;
    uint64_t ir_size;
    uint64_t compressed_size;
    uint32_t original_crc32;
    uint32_t payload_crc32;

    /* Default constructor: initializes all header fields to zero. */
    ArchiveHeader()
        : version(0),
          flags(0),
          reserved(0),
          original_size(0),
          entry_count(0),
          ir_size(0),
          compressed_size(0),
          original_crc32(0),
          payload_crc32(0) {}

    /* Returns true if archive was compressed with Intelligent Dedup + IR + LZ77. */
    bool is_intelligent_mode() const {
        return (flags & ARCHIVE_FLAG_INTELLIGENT) != 0;
    }

    /* Returns true if archive represents a 0-byte empty input file (TC-07). */
    bool is_empty_file() const {
        return (flags & ARCHIVE_FLAG_EMPTY_FILE) != 0;
    }

    /* Prints human-readable archive metadata via cout. */
    void print_info() const {
        cout << "ILCDE Archive Header {\n"
             << "  version:         " << (int)version << "\n"
             << "  mode:            " << (is_intelligent_mode() ? "Intelligent (Dedup+IR+LZ77)" : "Baseline (Raw LZ77)") << "\n"
             << "  empty_file:      " << (is_empty_file() ? "yes" : "no") << "\n"
             << "  original_size:   " << original_size << " B\n"
             << "  entry_count:     " << entry_count << "\n"
             << "  ir_size:         " << ir_size << " B\n"
             << "  compressed_size: " << compressed_size << " B\n"
             << "  archive_total:   " << (ARCHIVE_HEADER_SIZE + compressed_size) << " B\n"
             << "  original_crc32:  0x" << hex << original_crc32 << dec << "\n"
             << "  payload_crc32:   0x" << hex << payload_crc32 << dec << "\n"
             << "}\n";
    }
};

/*
 * Class: BinaryFormat
 *   Concrete utility class (no templates) providing IEEE 802.3 CRC32
 *   checksums and strictly validated packing/unpacking of .ilcde archives.
 */
class BinaryFormat {
public:
    /*
     * Method: compute_crc32
     *   Computes the standard IEEE 802.3 CRC32 checksum (reflected polynomial
     *   0xEDB88320) over 'len' bytes starting at 'data'.
     */
    static uint32_t compute_crc32(const void* data, size_t len);

    /* Convenience wrapper computing IEEE CRC32 over a std::string. */
    static uint32_t compute_crc32_str(const string& data);

    /*
     * Method: pack_archive
     *   Builds a complete .ilcde binary archive (48-byte little-endian header
     *   + compressed_payload), computing payload_crc32 automatically.
     *   Validates empty/non-empty invariants before emitting bytes.
     */
    static bool pack_archive(bool intelligent_mode,
                             uint64_t original_size,
                             uint64_t entry_count,
                             uint64_t ir_size,
                             uint32_t original_crc32,
                             const string& compressed_payload,
                             string& out_archive_bytes,
                             ArchiveHeader* out_header,
                             string& out_error);

    /*
     * Method: parse_header_bytes
     *   Parses and strictly validates the first 48 bytes of an .ilcde buffer:
     *   checks magic ("ILCD"), version (1), reserved (0), valid flag bits,
     *   and empty/non-empty size invariants.
     */
    static bool parse_header_bytes(const string& raw_bytes,
                                   ArchiveHeader& out_header,
                                   string& out_error);

    /*
     * Method: read_header_only
     *   Opens archive_path in binary mode, reads only the 48-byte header,
     *   validates header invariants, and verifies exact total file size
     *   matches 48 + compressed_size (overflow-safe subtraction check).
     */
    static bool read_header_only(const string& archive_path,
                                 ArchiveHeader& out_header,
                                 string& out_error);

    /*
     * Method: unpack_archive
     *   Parses and validates the 48-byte header, verifies exact payload byte
     *   count, extracts out_compressed_payload, and checks payload_crc32
     *   before allowing decompression to proceed (SRS NFR-07, TC-06).
     */
    static bool unpack_archive(const string& archive_bytes,
                               ArchiveHeader& out_header,
                               string& out_compressed_payload,
                               string& out_error);
};

}  // namespace ilcde

#endif  // ILCDE_CORE_BINARY_FORMAT_HPP
