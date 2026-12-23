# ILCDE Workflow

ILCDE is a C++17 log-compression application built to demonstrate how custom data structures support a practical processing pipeline. The CLI is the primary application interface; the browser UI is a supplementary visualization and teaching aid.

## Compression

```text
Log bytes
  -> InputHandler parses lines and preserves each line ending
  -> Queue processes entries in their original FIFO order
  -> Preprocessor extracts variable fields into normalized templates
  -> HashTables detect exact duplicates and reuse template IDs
  -> IRSerializer writes template references and parameter values
  -> LZ77 compresses the intermediate representation
  -> BinaryFormat writes the archive and CRC32 integrity metadata
```

The exact-duplicate table maps a line to its first occurrence. The template table maps a normalized pattern to a template ID. Both use separate-chaining `LinkedList` buckets and compare full keys after hashing. Entries, templates, parameters, and byte streams use `DynamicArray`; stable `merge_sort` ranks template frequencies.

The baseline mode skips normalization, deduplication, and IR serialization, then applies LZ77 to the original bytes. `compare` runs both modes so the effect of deduplication can be measured rather than assumed.

## Decompression and analysis

Decompression validates the archive header and payload CRC32 before decoding. It then reverses LZ77 and IR serialization, expands duplicate/template references, and restores original line endings. Before writing, it checks the reconstructed byte count and original CRC32. `stats` reads only the fixed 48-byte header; `verify` compares two files byte-for-byte.

## Data-structure demonstration

The console menu and browser explorer demonstrate hash-table insert, search, update, and delete; linked-list collision chains; FIFO queue loading; stack-based operation history; and merge-sort ranking. The browser pipeline separately shows normalized templates, deduplication records, and the contiguous parameter pool. The benchmark view contains verified native C++ results; it does not rerun a duplicate browser benchmark.

## SRS status

The implemented pipeline covers `FR-02`–`FR-14`, the core reliability, performance, portability, maintainability, and integrity objectives, and test cases `TC-01`–`TC-10`. `InputHandler` supports ordered multi-file reading, but the CLI currently accepts one input path per command; therefore the user-facing part of `FR-01` is partial. Processing is in-memory, as allowed by the SRS's initial-version limitation.

The automated C++ suite has 48,119 passing assertions across data-structure, module, and system tests. See [status.md](status.md) for phase evidence and [presentation.md](presentation.md) for the instructor-facing summary.
