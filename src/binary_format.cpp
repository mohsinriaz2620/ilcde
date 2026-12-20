/*
 * File: src/binary_format.cpp
 * Purpose:
 *   Implements IEEE 802.3 CRC32 and the 48-byte little-endian .ilcde
 *   container packer, header inspector, and integrity-checked unpacker
 *   (SRS FR-10, FR-14, NFR-07, TC-06, Section 7.3).
 *
 * Key Idea:
 *   Uses explicit portable byte-by-byte little-endian encoding (no raw
 *   struct memcpy) so archives behave identically across compilers and CPU
 *   endianness. Every unpack performs structural checks plus a CRC32 check
 *   on the compressed payload before any decompression happens.
 *
 * Complexity Summary:
 *   - compute_crc32:    O(N) time, O(1) extra space
 *   - pack / unpack:    O(N) time, O(N) space
 *   - read_header_only: O(1) time
 */

#include "core/binary_format.hpp"

#include <fstream>
#include <iostream>
#include <string>

using namespace std;
using namespace ilcde;

/*
 * Helper: write_u16_le / write_u32_le / write_u64_le
 *   Appends unsigned integers in explicit little-endian byte order so the
 *   .ilcde binary format stays portable across machines and compilers.
 */
static void write_u16_le(uint16_t value, string& out_bytes) {
    out_bytes.push_back((char)(value & 0xFFU));
    out_bytes.push_back((char)((value >> 8) & 0xFFU));
}

static void write_u32_le(uint32_t value, string& out_bytes) {
    for (int i = 0; i < 4; ++i) {
        out_bytes.push_back((char)((value >> (i * 8)) & 0xFFU));
    }
}

static void write_u64_le(uint64_t value, string& out_bytes) {
    for (int i = 0; i < 8; ++i) {
        out_bytes.push_back((char)((value >> (i * 8)) & 0xFFULL));
    }
}

/*
 * Helper: read_u16_le / read_u32_le / read_u64_le
 *   Reads little-endian unsigned integers starting at offset inside data.
 *   Callers must verify offset + width <= data.size() before calling.
 */
static uint16_t read_u16_le(const string& data, size_t offset) {
    uint16_t b0 = (uint16_t)(unsigned char)data[offset];
    uint16_t b1 = (uint16_t)(unsigned char)data[offset + 1];
    return (uint16_t)(b0 | (uint16_t)(b1 << 8));
}

static uint32_t read_u32_le(const string& data, size_t offset) {
    uint32_t result = 0;
    for (int i = 0; i < 4; ++i) {
        result |= ((uint32_t)(unsigned char)data[offset + (size_t)i]) << (i * 8);
    }
    return result;
}

static uint64_t read_u64_le(const string& data, size_t offset) {
    uint64_t result = 0;
    for (int i = 0; i < 8; ++i) {
        result |= ((uint64_t)(unsigned char)data[offset + (size_t)i]) << (i * 8);
    }
    return result;
}

/*
 * Helper: validate_header_invariants
 *   Verifies version, reserved bytes, flag bits, and empty vs non-empty
 *   consistency invariants after decoding the raw header fields.
 */
static bool validate_header_invariants(const ArchiveHeader& header, string& out_error) {
    if (header.version != ARCHIVE_VERSION) {
        out_error = "Unsupported .ilcde archive version.";
        return false;
    }
    if (header.reserved != 0) {
        out_error = "Corrupted .ilcde header: non-zero reserved bytes.";
        return false;
    }

    const uint8_t allowed_mask = (uint8_t)(ARCHIVE_FLAG_INTELLIGENT | ARCHIVE_FLAG_EMPTY_FILE);
    if ((header.flags & (uint8_t)(~allowed_mask)) != 0) {
        out_error = "Corrupted .ilcde header: unknown flag bits set.";
        return false;
    }

    if (header.is_empty_file()) {
        if (header.original_size != 0 ||
            header.entry_count != 0 ||
            header.ir_size != 0 ||
            header.compressed_size != 0 ||
            header.original_crc32 != 0 ||
            header.payload_crc32 != 0) {
            out_error = "Corrupted .ilcde header: empty-file flag contradicts non-zero metadata.";
            return false;
        }
    } else {
        if (header.original_size == 0) {
            out_error = "Corrupted .ilcde header: zero original_size without empty-file flag.";
            return false;
        }
        if (header.entry_count == 0 || header.entry_count > header.original_size) {
            out_error = "Corrupted .ilcde header: entry_count out of valid range.";
            return false;
        }
        if (header.ir_size == 0) {
            out_error = "Corrupted .ilcde header: ir_size cannot be zero for non-empty file.";
            return false;
        }
        if (header.compressed_size == 0) {
            out_error = "Corrupted .ilcde header: compressed_size cannot be zero for non-empty file.";
            return false;
        }
    }

    return true;
}

/*
 * Method: BinaryFormat::compute_crc32
 *   Builds the standard 256-entry IEEE 802.3 CRC32 lookup table on first
 *   use (polynomial 0xEDB88320) and processes 'len' bytes cleanly.
 */
uint32_t BinaryFormat::compute_crc32(const void* data, size_t len) {
    static uint32_t table[256];
    static bool initialized = false;

    if (!initialized) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int bit = 0; bit < 8; ++bit) {
                if ((c & 1U) != 0) {
                    c = 0xEDB88320U ^ (c >> 1);
                } else {
                    c = c >> 1;
                }
            }
            table[i] = c;
        }
        initialized = true;
    }

    uint32_t crc = 0xFFFFFFFFU;
    const unsigned char* bytes = (const unsigned char*)data;
    for (size_t i = 0; i < len; ++i) {
        uint32_t idx = (crc ^ (uint32_t)bytes[i]) & 0xFFU;
        crc = table[idx] ^ (crc >> 8);
    }

    return crc ^ 0xFFFFFFFFU;
}

/* Convenience wrapper computing IEEE CRC32 over a std::string. */
uint32_t BinaryFormat::compute_crc32_str(const string& data) {
    if (data.empty()) {
        return compute_crc32("", 0);
    }
    return compute_crc32(data.data(), data.size());
}

/*
 * Method: BinaryFormat::pack_archive
 *   Populates ArchiveHeader, validates invariants, writes the exact 48-byte
 *   little-endian header starting with "ILCD", and appends compressed_payload.
 */
bool BinaryFormat::pack_archive(bool intelligent_mode,
                                uint64_t original_size,
                                uint64_t entry_count,
                                uint64_t ir_size,
                                uint32_t original_crc32,
                                const string& compressed_payload,
                                string& out_archive_bytes,
                                ArchiveHeader* out_header,
                                string& out_error) {
    out_archive_bytes.clear();
    out_error.clear();

    ArchiveHeader header;
    header.version = ARCHIVE_VERSION;
    header.reserved = 0;
    header.flags = 0;
    if (intelligent_mode) {
        header.flags = (uint8_t)(header.flags | ARCHIVE_FLAG_INTELLIGENT);
    }

    if (original_size == 0) {
        header.flags = (uint8_t)(header.flags | ARCHIVE_FLAG_EMPTY_FILE);
        header.original_size = 0;
        header.entry_count = 0;
        header.ir_size = 0;
        header.compressed_size = 0;
        header.original_crc32 = 0;
        header.payload_crc32 = 0;
        if (!compressed_payload.empty() || entry_count != 0 || ir_size != 0 || original_crc32 != 0) {
            out_error = "Cannot pack empty archive with non-zero metadata or payload.";
            return false;
        }
    } else {
        header.original_size = original_size;
        header.entry_count = entry_count;
        header.ir_size = ir_size;
        header.compressed_size = (uint64_t)compressed_payload.size();
        header.original_crc32 = original_crc32;
        header.payload_crc32 = compute_crc32_str(compressed_payload);
    }

    if (!validate_header_invariants(header, out_error)) {
        return false;
    }

    out_archive_bytes.reserve(ARCHIVE_HEADER_SIZE + compressed_payload.size());

    /* 0x00..0x03: Magic "ILCD" */
    out_archive_bytes.push_back('I');
    out_archive_bytes.push_back('L');
    out_archive_bytes.push_back('C');
    out_archive_bytes.push_back('D');

    /* 0x04..0x07: Version, Flags, Reserved */
    out_archive_bytes.push_back((char)header.version);
    out_archive_bytes.push_back((char)header.flags);
    write_u16_le(header.reserved, out_archive_bytes);

    /* 0x08..0x27: Sizes and Entry Count */
    write_u64_le(header.original_size, out_archive_bytes);
    write_u64_le(header.entry_count, out_archive_bytes);
    write_u64_le(header.ir_size, out_archive_bytes);
    write_u64_le(header.compressed_size, out_archive_bytes);

    /* 0x28..0x2F: Dual CRC32 Checksums */
    write_u32_le(header.original_crc32, out_archive_bytes);
    write_u32_le(header.payload_crc32, out_archive_bytes);

    /* 0x30..: Compressed Payload */
    out_archive_bytes.append(compressed_payload);

    if (out_header != nullptr) {
        *out_header = header;
    }

    return true;
}

/*
 * Method: BinaryFormat::parse_header_bytes
 *   Reads and validates the 48-byte header prefix from raw_bytes.
 */
bool BinaryFormat::parse_header_bytes(const string& raw_bytes,
                                      ArchiveHeader& out_header,
                                      string& out_error) {
    out_header = ArchiveHeader();
    out_error.clear();

    if (raw_bytes.size() < ARCHIVE_HEADER_SIZE) {
        out_error = "Corrupted .ilcde file: smaller than 48-byte header.";
        return false;
    }

    if (raw_bytes[0] != 'I' ||
        raw_bytes[1] != 'L' ||
        raw_bytes[2] != 'C' ||
        raw_bytes[3] != 'D') {
        out_error = "Invalid .ilcde file: bad magic identifier (expected 'ILCD').";
        return false;
    }

    out_header.version = (uint8_t)(unsigned char)raw_bytes[4];
    out_header.flags = (uint8_t)(unsigned char)raw_bytes[5];
    out_header.reserved = read_u16_le(raw_bytes, 6);
    out_header.original_size = read_u64_le(raw_bytes, 8);
    out_header.entry_count = read_u64_le(raw_bytes, 16);
    out_header.ir_size = read_u64_le(raw_bytes, 24);
    out_header.compressed_size = read_u64_le(raw_bytes, 32);
    out_header.original_crc32 = read_u32_le(raw_bytes, 40);
    out_header.payload_crc32 = read_u32_le(raw_bytes, 44);

    if (!validate_header_invariants(out_header, out_error)) {
        out_header = ArchiveHeader();
        return false;
    }

    return true;
}

/*
 * Method: BinaryFormat::read_header_only
 *   Reads only the first 48 bytes from disk to inspect metadata quickly
 *   while verifying the total file size matches 48 + compressed_size
 *   using overflow-safe subtraction.
 */
bool BinaryFormat::read_header_only(const string& archive_path,
                                    ArchiveHeader& out_header,
                                    string& out_error) {
    out_header = ArchiveHeader();
    out_error.clear();

    ifstream in(archive_path.c_str(), ios::in | ios::binary);
    if (!in.is_open()) {
        out_error = "Cannot open archive file: " + archive_path;
        return false;
    }

    in.seekg(0, ios::end);
    streampos end_pos = in.tellg();
    if (end_pos < 0) {
        out_error = "Failed to determine archive file size: " + archive_path;
        return false;
    }

    const uint64_t total_size = (uint64_t)end_pos;
    if (total_size < (uint64_t)ARCHIVE_HEADER_SIZE) {
        out_error = "Corrupted .ilcde file: smaller than 48-byte header.";
        return false;
    }

    in.seekg(0, ios::beg);
    string header_bytes;
    header_bytes.resize(ARCHIVE_HEADER_SIZE);
    in.read(&header_bytes[0], (streamsize)ARCHIVE_HEADER_SIZE);
    if (!in) {
        out_error = "Failed reading header bytes from archive: " + archive_path;
        return false;
    }

    if (!parse_header_bytes(header_bytes, out_header, out_error)) {
        return false;
    }

    const uint64_t actual_payload_size = total_size - (uint64_t)ARCHIVE_HEADER_SIZE;
    if (actual_payload_size != out_header.compressed_size) {
        out_header = ArchiveHeader();
        out_error = "Corrupted .ilcde file: file size does not match header compressed_size.";
        return false;
    }

    return true;
}

/*
 * Method: BinaryFormat::unpack_archive
 *   Validates the 48-byte header, exact payload byte length, and verifies
 *   CRC32(payload) == header.payload_crc32 before returning the payload.
 */
bool BinaryFormat::unpack_archive(const string& archive_bytes,
                                  ArchiveHeader& out_header,
                                  string& out_compressed_payload,
                                  string& out_error) {
    out_header = ArchiveHeader();
    out_compressed_payload.clear();
    out_error.clear();

    if (!parse_header_bytes(archive_bytes, out_header, out_error)) {
        return false;
    }

    const uint64_t actual_payload_size =
        (uint64_t)(archive_bytes.size() - ARCHIVE_HEADER_SIZE);
    if (actual_payload_size != out_header.compressed_size) {
        out_header = ArchiveHeader();
        out_error = "Corrupted .ilcde archive: payload length mismatch (truncated or trailing bytes).";
        return false;
    }

    if (out_header.compressed_size > 0) {
        out_compressed_payload =
            archive_bytes.substr(ARCHIVE_HEADER_SIZE, (size_t)out_header.compressed_size);
    }

    uint32_t actual_crc = compute_crc32_str(out_compressed_payload);
    if (actual_crc != out_header.payload_crc32) {
        out_header = ArchiveHeader();
        out_compressed_payload.clear();
        out_error = "Corrupted .ilcde archive: payload CRC32 checksum mismatch.";
        return false;
    }

    return true;
}
