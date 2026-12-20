/*
 * File: include/core/ir_serializer.hpp
 * Purpose:
 *   Declares the IRSerializer module responsible for packing and unpacking
 *   a DeduplicatedStream into a compact binary Intermediate Representation
 *   (IR) byte stream ready for Phase 3 LZ77 compression
 *   (SRS FR-08, FR-14, NFR-07, Section 7.1 Stage 6).
 *
 * Binary IR Layout:
 *   [3 B magic "IR\x01"]
 *   [varint num_templates] [varint num_records] [varint num_params]
 *   [Template Dictionary]:   num_templates x ([varint len] + template bytes)
 *   [Entry Descriptors]:     num_records   x (1 B ctrl + optional varint high bits)
 *     ctrl bit 7:    1 = EXACT_DUP, 0 = TEMPLATE_INST
 *     ctrl bits 6-5: LineEnding (0..3)
 *     ctrl bit 4:    1 = ref_id >= 16 (continuation varint follows), 0 otherwise
 *     ctrl bits 3-0: low 4 bits of ref_id
 *   [Parameter Value Pool]:  num_params    x ([varint len] + raw param bytes)
 *
 * Complexity Summary:
 *   - serialize / deserialize: O(M) time, O(M) space (M = IR byte size)
 */

#ifndef ILCDE_CORE_IR_SERIALIZER_HPP
#define ILCDE_CORE_IR_SERIALIZER_HPP

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>

#include "core/types.hpp"

namespace ilcde {

using namespace std;

/*
 * Class: IRSerializer
 *   Concrete utility class (no templates) encoding DeduplicatedStream
 *   objects into compact binary bytes with strict structural validation
 *   during deserialization so corrupted streams fail cleanly.
 */
class IRSerializer {
public:
    /*
     * Method: write_varint
     *   Encodes an unsigned 64-bit integer using unsigned LEB128 variable-
     *   length byte encoding (7 data bits per byte, MSB continuation flag).
     */
    static void write_varint(uint64_t value, string& out_bytes);

    /*
     * Method: read_varint
     *   Decodes an unsigned LEB128 VarInt from in_bytes starting at
     *   inout_cursor. Rejects truncated streams and overflows (> 10 bytes).
     */
    static bool read_varint(const string& in_bytes,
                            size_t& inout_cursor,
                            uint64_t& out_value,
                            string& out_error);

    /*
     * Method: serialize
     *   Packs stream into out_bytes using the compact IR binary format.
     *   Validates record tags and reference bounds before emitting bytes.
     */
    static bool serialize(const DeduplicatedStream& stream,
                          string& out_bytes,
                          string& out_error);

    /*
     * Method: deserialize
     *   Unpacks and strictly validates a binary IR buffer into out_stream:
     *   checks magic, length bounds, sentinel validity in every template,
     *   record reference bounds, exact parameter count, and trailing bytes.
     */
    static bool deserialize(const string& in_bytes,
                            DeduplicatedStream& out_stream,
                            string& out_error);
};

}  // namespace ilcde

#endif  // ILCDE_CORE_IR_SERIALIZER_HPP
