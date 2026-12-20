# ILCDE System Architecture & Demonstration Design

**Project:** Intelligent Log Compression and Deduplication Engine (ILCDE)  
**Standard:** C++17 (Zero external libraries; custom core data structures)  
**Target Platforms:** Windows (MinGW-w64 / MSYS2 GCC) & Linux (GCC / Clang)  
**Reference Specification:** [SRS.md](../SRS.md)

---

## 1. Architectural Overview

ILCDE follows a strict layered, modular pipeline architecture separating **Custom Data Structures**, **Core Compression/Deduplication Stages**, **Binary Container I/O**, and **CLI / Benchmarking**.

```text
+-----------------------------------------------------------------------------------+
|                            CLI & Benchmark Layer                                  |
|         (Argument Parser, Commands: compress | decompress | compare | stats)      |
+-----------------------------------------------------------------------------------+
          |                              |                                |
          v                              v                                v
+-------------------+        +-----------------------+        +---------------------+
|  Input / Output   |        |  Intelligent Pipeline |        | Performance & Test  |
|  Binary Handler   |------->|  1. Preprocessor      |------->| Analyzer            |
|  (Byte & Newline  |        |  2. PatternDetector   |        | (CR, SS%, DR%, MB/s |
|   Preservation)   |        |  3. Deduplicator      |        |  Baseline Raw LZ77) |
+-------------------+        |  4. IR Serializer     |        +---------------------+
                             |  5. LZ77 Engine       |
                             |  6. .ilcde Formatter  |
                             +-----------------------+
                                         |
                                         v
+-----------------------------------------------------------------------------------+
|                        Custom DSA Foundation Layer (ds/)                          |
|  DynamicArray<T> | LinkedList<T> | HashTable<K,V> | Queue<T> | Stack<T> | Sorter  |
+-----------------------------------------------------------------------------------+
```

---

## 2. Workspace Directory Structure

```text
proj/
├── SRS.md                      # Software Requirements Specification
├── status.md                   # Multi-agent engineering log, SDLC phases & handoff state
├── .gitignore                  # Build artifacts and temporary outputs exclusion
├── Makefile                    # Cross-platform GNU Make build configuration
├── scripts/
│   ├── build.ps1               # Windows PowerShell native GCC build script
│   ├── build.sh                # Linux POSIX build script
│   └── demo.ps1                # End-to-end automated project demonstration script
├── docs/
│   └── ARCHITECTURE.md         # Detailed architecture, binary format & demo plan
├── include/
│   ├── ds/                     # Custom course-outline data structures (no STL containers)
│   │   ├── dynamic_array.hpp   # Resizable contiguous array
│   │   ├── linked_list.hpp     # Singly linked list for hash chaining & occurrence lists
│   │   ├── hash_table.hpp      # Separate-chaining hash table (FNV-1a + collision check)
│   │   ├── queue.hpp           # Circular FIFO queue for entry pipeline buffering
│   │   ├── stack.hpp           # LIFO stack for encoding/formatting helpers
│   │   └── merge_sort.hpp      # O(N log N) stable merge sort for template ranking
│   ├── core/                   # Core processing pipeline modules
│   │   ├── types.hpp           # Shared structs (LogEntry, Token, TemplateEntry, Stats)
│   │   ├── input_handler.hpp   # Binary-exact reader/writer with newline tracking
│   │   ├── preprocessor.hpp    # Deterministic tokenizer & variable normalizer
│   │   ├── pattern_detector.hpp# Fingerprinting & TemplateDictionary manager
│   │   ├── deduplicator.hpp    # Exact-line & template-based deduplication
│   │   ├── ir_serializer.hpp   # Intermediate Representation encoder & decoder
│   │   ├── lz77.hpp            # Hash-chain sliding-window LZ77 compressor/decompressor
│   │   ├── binary_format.hpp   # .ilcde file container header, CRC32 & framing
│   │   └── engine.hpp          # Orchestrator for Intelligent & Baseline pipelines
│   └── cli/
│       ├── cli_app.hpp         # Command-line parser and formatted report printer
│       └── benchmark.hpp       # Baseline vs. Intelligent comparator & byte verifier
├── src/                        # Corresponding .cpp translation units + main.cpp
├── tests/                      # Unit tests (DSA) + System test suite (TC-01 .. TC-10)
├── datasets/                   # 4 benchmark log datasets + SRS showcase sample
└── bin/                        # Compiled binaries (git-ignored)
```

---

## 3. Custom Data Structures Design (`include/ds/`)

To satisfy SRS Section 2.5 Constraint #2 and Section 6.1, core containers are implemented manually inside a single flat `namespace ilcde` with minimal templates and standard `new`/`delete`:

| Data Structure | Implementation Details | Role in ILCDE | Complexity |
|---|---|---|---|
| `DynamicArray<T>` | Standard heap array (`new T[]`/`delete[]`), 2x geometric growth, Rule of 5, `print()` | Token buffers, template table, parameter lists, byte streams | $O(1)$ amortized push, $O(1)$ index |
| `LinkedList<T>` | Node-based singly linked list with `head_`/`tail_` pointers, `get_head()`, `remove_at()`, `remove_value()` | Collision chains inside `HashTable` buckets | $O(1)$ insert, $O(k)$ bucket scan |
| `HashTable` (non-template) | Concrete `string -> int` table backed by `DynamicArray<LinkedList<HashEntry>>`, 64-bit FNV-1a hash, auto-rehash at load factor $> 0.75$, explicit key equality check (`FR-05`) | `TemplateDictionary` lookup & `ExactDuplicate` index | $O(1)$ avg lookup/insert |
| `Queue<T>` | Circular ring-buffer FIFO queue (`new T[]`/`delete[]`) | Sequential log entry batching between `InputHandler` and `Preprocessor` | $O(1)$ enqueue/dequeue |
| `Stack<T>` | Array-backed LIFO stack using `DynamicArray<T>` | Variable-length integer decoding, path/token reversal | $O(1)$ push/pop |
| `merge_sort<T>` | Textbook stable merge sort over `DynamicArray<T>` using single temp array (`new T[]`) and `operator<` | Sorting discovered templates by frequency and space saved (`Section 6.1.D`) | $O(N \log N)$ worst-case |

---

## 4. Pipeline Module Specifications (`include/core/`)

### 4.1 Binary-Exact Input & Line-Ending Preservation (`InputHandler`)
- **Problem:** Windows (`\r\n`), Unix (`\n`), old Mac (`\r`), mixed line endings, or final lines lacking a trailing newline must reconstruct **byte-for-byte** (`NFR-02`, `FR-11`).
- **Design:** Files are opened in `std::ios::binary`. Each line is parsed into raw content bytes plus a 2-bit `LineEnding` tag:
  - `0x00`: `NONE` (EOF without trailing newline)
  - `0x01`: `LF` (`\n`)
  - `0x02`: `CRLF` (`\r\n`)
  - `0x03`: `CR` (`\r`)

### 4.2 Deterministic Escape-Safe Preprocessor (`Preprocessor`)
- Uses fast hand-written finite-state scanners (avoiding `std::regex` backtracking overhead) to detect variable tokens in priority order:
  1. **`TIME` (`0x01`)**: ISO-8601 dates/times (`YYYY-MM-DD[T ]HH:MM:SS[.mmm][Z|+HH:MM]`), slash dates (`YYYY/MM/DD`, `DD/Mon/YYYY:HH:MM:SS`), syslog dates (`Mon DD HH:MM:SS`), and standalone clock times (`HH:MM:SS[.mmm]`, `HH:MM`).
  2. **`UUID` (`0x02`)**: Canonical 36-char `8-4-4-4-12` hex strings.
  3. **`IP` (`0x03`)**: Valid IPv4 addresses (`a.b.c.d` where each decimal octet is `0..255`).
  4. **`HEX` (`0x04`)**: Hexadecimal literals prefixed with `0x` or `0X`.
  5. **`ID` (`0x05`)**: Standalone signed/unsigned numeric identifiers and decimals at token boundaries.
- **Collision-Free Placeholder Encoding:**
  - In internal normalized templates, a placeholder slot is encoded using ASCII Unit Separator sentinel `0x1F` followed by the 1-byte parameter type code (`0x01`..`0x05`).
  - Any literal `0x1F` byte present in the raw log is escaped as `0x1F 0x00`.
  - **Guarantee:** Even if a raw log line literally contains `{IP}` or `{TIME}` (`TC-09`), normalization and reconstruction are 100% unambiguous and lossless. Human-readable reports format `0x1F <type>` as `{TIME}`, `{UUID}`, `{IP}`, `{HEX}`, `{ID}`.

### 4.3 Fingerprinting & Two-Tier Deduplication (`PatternDetector` & `Deduplicator`)
- **64-bit FNV-1a Fingerprinting (`FR-05`)**: Computed over normalized template bytes. Lookups in `HashTable` always perform full byte-string comparison on hash match to eliminate false-positive collisions.
- **Tier 1 — Exact Duplicate Detection (`FR-06`)**:
  - Tracks full raw lines `(content + line_ending)` in an exact-match `HashTable`.
  - If line $i$ is identical to an earlier line $j$, it emits `RecordType::EXACT_DUP` referencing entry $j$, storing zero parameter strings.
- **Tier 2 — Template-Based Deduplication (`FR-07`, `FR-08`)**:
  - Maps normalized template to `TemplateID` (`uint32_t`, VarInt encoded) in `TemplateDictionary` and stores only `(TemplateID, LineEnding, [param_1 .. param_m])`.

### 4.4 Intermediate Representation (`IRSerializer`)
Structured into three contiguous sections to maximize downstream LZ77 locality:
1. **Template Dictionary Block**: `varint(num_templates)` followed by `[varint(len), template_bytes]` for each unique template.
2. **Entry Descriptor Stream**: `varint(num_entries)` followed by compact 1-byte control headers + VarInt IDs:
   - Bit 7 = `1` (`EXACT_DUP`): Bits `6..0` + continuation VarInt encode `source_entry_index`.
   - Bit 7 = `0` (`TEMPLATE_INST`): Bits `6..5` encode `LineEnding` (`0..3`); Bits `4..0` + continuation VarInt encode `TemplateID`.
3. **Contiguous Parameter Value Stream**: Length-prefixed original parameter strings (`[varint(len), raw_bytes]`). Grouping variable values together lets shared prefixes across consecutive timestamps (`2026-12-20 12:...`) and IPs (`192.168.1....`) compress tightly under LZ77.

### 4.5 Hash-Chain Sliding-Window LZ77 (`LZ77Engine`)
- **Parameters:** 32 KB sliding search window (`MAX_OFFSET = 32768`), lookahead match length `3..258` (`MIN_MATCH = 3`, `MAX_MATCH = 258`).
- **Acceleration (`NFR-01`)**: Fixed `head[32768]` and `prev[32768]` circular arrays index 3-byte trigrams, bounding match searches to `MAX_CHAIN = 64` steps ($O(N)$ throughput).
- **Flag-Grouped Token Framing (Preventing Unique-File Bloat for `TC-04`)**:
  - Processes items in groups of 8 preceded by a 1-byte bitmask:
    - `bit == 0` → **Literal**: 1 raw byte.
    - `bit == 1` → **Match**: 3 bytes (`uint16_t(offset - 1)` little-endian + `uint8_t(length - 3)`).
  - Worst-case overhead on completely random data is capped at 12.5% instead of 300% naive triple expansion.

---

## 5. Custom Binary Container Format (`.ilcde`)

Every compressed output file starts with a fixed **48-byte little-endian header** (`FR-10`, `NFR-07`):

| Offset | Size | Field | Description |
|---|---|---|---|
| `0x00` | 4 B | `magic` | ASCII `"ILCD"` (`0x49 0x4C 0x43 0x44`) |
| `0x04` | 1 B | `version` | Format version (`0x01`) |
| `0x05` | 1 B | `flags` | Bit 0: `1` = Intelligent Pipeline, `0` = Baseline Raw LZ77; Bit 1: `1` = Empty File |
| `0x06` | 2 B | `reserved` | Zero-padded (`0x0000`) |
| `0x08` | 8 B | `original_size` | Exact byte count of uncompressed input file |
| `0x10` | 8 B | `entry_count` | Total number of log entries (lines) |
| `0x18` | 8 B | `ir_size` | Uncompressed Intermediate Representation byte count |
| `0x20` | 8 B | `compressed_size` | Byte length of the LZ77 compressed payload following header |
| `0x28` | 4 B | `original_crc32` | IEEE 802.3 CRC32 checksum of original raw file bytes |
| `0x2C` | 4 B | `payload_crc32` | IEEE 802.3 CRC32 checksum of compressed payload bytes |
| `0x30` | `N` B | `payload` | LZ77-compressed IR stream (or raw stream in baseline mode) |

**Integrity Verification (`TC-06`, `NFR-07`):**
1. Validate file size $\ge 48$ bytes, `magic == "ILCD"`, `version == 1`, and remaining bytes `== compressed_size`.
2. Verify `CRC32(payload) == payload_crc32` *before* unpacking.
3. Verify reconstructed output length `== original_size` and `CRC32(output) == original_crc32` *after* unpacking.

---

## 6. Four-Phase SDLC & SRS Execution Roadmap

| Phase | SDLC Stage | Scope & SRS Mapping | Key Deliverables |
|---|---|---|---|
| **Phase 1** | Planning, Architectural Design & DSA Foundation | SRS Sec 2.5, 3, 6.1, 7 | `docs/ARCHITECTURE.md`, `status.md`, build scripts, custom `DynamicArray`, `LinkedList`, `HashTable`, `Queue`, `Stack`, `MergeSort` + DSA unit tests |
| **Phase 2** | Core Domain Design & Deduplication Implementation | SRS `FR-01`..`FR-08`, Sec 6.2.B–D | `InputHandler`, `Preprocessor` (`{TIME}`, `{IP}`, `{UUID}`, `{HEX}`, `{ID}`), `PatternDetector`, `Deduplicator`, `IRSerializer` + unit tests |
| **Phase 3** | Compression Engine, Binary Format & Decompression | SRS `FR-09`..`FR-11`, `FR-14`, `NFR-02`, `NFR-07`, Sec 6.2.A | `LZ77Engine` (hash-chain encoder/decoder), `.ilcde` container + CRC32, Intelligent & Baseline orchestrators, round-trip byte-identity verification |
| **Phase 4** | CLI Integration, Benchmarking, System Testing & Demo | SRS `FR-12`..`FR-14`, `UC-01`..`UC-04`, `TC-01`..`TC-10`, Sec 9 & 12 | Full `ilcde` CLI (`compress`, `decompress`, `compare`, `stats`), 4 benchmark datasets, automated `TC-01..TC-10` runner, `scripts/demo.ps1`, final report |

---

## 7. Demonstration Plan (In-Folder Execution)

The project demonstration is designed to run end-to-end inside this folder without external dependencies:

1. **Build Step:**
   - Windows: `powershell -ExecutionPolicy Bypass -File .\scripts\build.ps1`
   - Linux: `make` or `./scripts/build.sh`
   - Produces `bin/ilcde` (CLI executable) and `bin/ilcde_tests` (automated test runner).

2. **Interactive CLI Commands (`UC-01` .. `UC-04`):**
   - `.\bin\ilcde compress datasets\02_template_variables.log out.ilcde` — Runs intelligent compression and prints `FR-12` metrics + top recurring templates sorted via custom `MergeSort`.
   - `.\bin\ilcde decompress out.ilcde restored.log` — Reconstructs original log and verifies CRC32 integrity.
   - `.\bin\ilcde stats out.ilcde` — Inspects archive metadata without writing output.
   - `.\bin\ilcde compare datasets\04_mixed_realistic.log` — Runs **Baseline (Raw LZ77)** vs **Intelligent (Dedup + Template IR + LZ77)** side-by-side (`FR-13`, `UC-04`).

3. **Automated 4-Act Showcase (`.\scripts\demo.ps1`):**
   - **Act 1 (SRS Example Walkthrough):** Compresses the exact log snippet from `SRS.md` Section 1.2, displaying extracted templates (`[{TIME}] ERROR Connection timeout at server {IP}`) and deduplication counts.
   - **Act 2 (Lossless Proof):** Decompresses and runs cryptographic `SHA-256` + byte-level comparison showing 100% identity.
   - **Act 3 (4-Dataset Benchmark Matrix):** Evaluates all 4 SRS Section 9.4 categories (*Highly Repetitive*, *Recurring Templates with Variables*, *Mostly Unique*, *Mixed Production*) and outputs a comparative table ($O$, IR Size, Baseline $C$, Intelligent $C$, $CR$, $SS\%$, $DR\%$, MB/s).
   - **Act 4 (Automated `TC-01`..`TC-10` Suite):** Executes all 10 SRS test cases including empty files (`TC-07`), corrupted archive detection (`TC-06`), and special/escaped characters (`TC-09`).
