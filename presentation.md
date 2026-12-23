# Intelligent Log Compression and Deduplication Engine

## Slide 1 — Problem and objective

- Server logs repeatedly store common message structure alongside changing values such as timestamps, addresses, and identifiers.
- ILCDE tests whether explicit template-level deduplication can reduce this redundancy before general-purpose sequence compression.
- The design objective is lossless reconstruction: output bytes, record order, and line endings must remain unchanged.
- The project demonstrates data-structure choices in a working C++17 application rather than as isolated examples.

## Slide 2 — End-to-end processing model

```text
Input bytes -> line records -> normalization -> deduplication -> compact IR
            -> LZ77 -> archive with integrity metadata
```

- `InputHandler` reads bytes and records each line ending.
- `Preprocessor` recognizes variable fields and builds normalized templates.
- `PatternDeduplicator` creates exact-duplicate references and template instances.
- `IRSerializer`, `LZ77Engine`, and `BinaryFormat` encode, compress, and frame the output.
- Decompression reverses these stages and validates the result before writing it.
- The four GUI views demonstrate pipeline stages and baseline/intelligent comparison; archive-header inspection, CRC gates, decompression, source/restored SHA-256, and a temporary bit-flip test; DSA insert/search/update/delete and FIFO loading; and operation-complexity comparison.
- SHA-256 compares source and restored bytes only after integrity checks pass; the C++ CLI remains the primary application.

## Slide 3 — Data structures as algorithmic choices

| Structure | Role | Complexity and rationale |
|---|---|---|
| `DynamicArray` | Entries, templates, parameters, byte buffers | Amortized `O(1)` append and `O(1)` indexing; contiguous storage suits sequential processing. |
| `HashTable` + `LinkedList` | Exact-line and normalized-template indexes | Average `O(1)` lookup; separate chaining handles collisions, with full-key equality preventing false matches. |
| `Queue` | Ordered entry ingestion | `O(1)` FIFO operations preserve input order. |
| `merge_sort` | Rank templates by frequency | Stable `O(U log U)` sorting for `U` unique templates. |
| `Stack` | Recent-operation history in the DSA explorer | `O(1)` amortized push/pop; educational support, not a required compression stage. |

Hash lookup is average-case, not a worst-case guarantee: a collision chain may require `O(k)` comparisons for `k` entries in one bucket.

## Slide 4 — Intelligent deduplication and compact representation

- Tier 1 checks complete log lines and references the first identical occurrence.
- Tier 2 maps normalized templates to dictionary IDs while retaining each occurrence's original parameter values.
- Internal typed sentinels distinguish variable fields from literal input, so reconstruction is unambiguous.
- The intermediate representation (IR) stores template definitions, compact references, line-ending tags, and a contiguous parameter pool.
- This separates repeated structure from variable data and gives LZ77 repeated sequences to exploit.

## Slide 5 — Compression, integrity, and reconstruction

- Baseline mode applies LZ77 directly to raw input; intelligent mode applies it to the deduplicated IR.
- The LZ77 encoder uses a 32 KiB sliding window and a trigram hash chain capped at 64 candidates, bounding search work per input position.
- A 48-byte `ILCD` header records format metadata, sizes, mode, and CRC32 checksums.
- Decompression verifies the header and payload checksum before decoding, then checks reconstructed size and original CRC32 before writing.
- An independent byte-for-byte comparison confirms lossless output; CRC32 is an integrity check, not a cryptographic proof.

## Slide 6 — Evidence, limits, and conclusion

- Automated C++ tests: **48,119 / 48,119 assertions passed**, including `TC-01`–`TC-10`.
- Highly repetitive dataset: **114,657 B** raw; intelligent archive **504 B**, versus **1,839 B** baseline.
- Mostly unique dataset: intelligent output is **9.1% larger** than baseline because template metadata outweighs deduplication; the method is not assumed to win on every input.
- `TC-08`: **2,236,000 B** across 40,000 lines compressed to **2,664 B** in the recorded test run.
- The browser GUI is an instructional visualization; the C++ CLI is the primary application. `InputHandler` supports multiple files, but the CLI currently accepts one input path per command (`FR-01` is partially exposed). Processing is in-memory.

**Conclusion:** Custom indexing, sequential containers, compact representation, and bounded-window compression form a coherent application of data-structure theory, with byte-level tests and baseline comparisons making the trade-offs observable.
