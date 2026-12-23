# ILCDE — Intelligent Log Compression and Deduplication Engine

**ILCDE v1.0.0** is a standalone, cross-platform **C++17** Data Structures and Algorithms (DSA) project that compresses and losslessly restores structured server log files using custom-built data structures, deterministic template extraction, two-tier deduplication, compact Intermediate Representation (IR), hash-chain accelerated LZ77 compression, and CRC32-verified `.ilcde` binary archives.

> **Zero External Libraries.** Every core container (`DynamicArray`, `LinkedList`, `HashTable`, `Queue`, `Stack`), sorting algorithm (`merge_sort`), tokenizer, deduplicator, LZ77 engine, and CRC32 integrity layer is implemented from scratch in C++17.

---

## Architecture & Processing Pipeline

```text
Compression (Intelligent Mode):
  .log / .txt
     --> InputHandler (binary-exact read + 2-bit LineEnding tag)
     --> Queue<RawLogEntry> (strict FIFO ingestion)
     --> Preprocessor (deterministic FSM: {TIME}, {UUID}, {IP}, {HEX}, {ID})
     --> PatternDeduplicator (HashTable Tier-1 Exact Dup + Tier-2 Template Dict + MergeSort)
     --> IRSerializer ("IR\x01", LEB128 VarInts, compact 1-byte record descriptors)
     --> LZ77Engine (32 KB sliding window, trigram hash chain, 8-item flag bitmask)
     --> BinaryFormat (48-byte "ILCD" header + dual IEEE 802.3 CRC32)
     --> .ilcde archive

Compression (Baseline Mode --baseline):
  .log / .txt --> LZ77Engine (raw bytes) --> BinaryFormat --> .ilcde archive

Decompression (Dual Integrity Gates):
  .ilcde --> Gate 1: Magic/Header/Payload CRC32 --> LZ77 Decompress
         --> (IR Deserialize + Reconstruct + LineEnding Restore)
         --> Gate 2: Original Size + Entry Count + Original CRC32 --> Write Output
```

For full binary layout diagrams and design rationale, see [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

---

## Quick Start

### Prerequisites
- `g++` with C++17 support (verified on Windows with MSYS2/MinGW-w64 `g++ 15.2.0`; Linux with GCC/Clang).
- Strictly compiled with `-std=c++17 -O3 -Wall -Wextra -Werror -Iinclude` (zero warnings, zero errors).

### Build

**Windows (PowerShell):**
```powershell
.\scripts\build.ps1
```

**Linux / macOS (Bash):**
```bash
chmod +x scripts/build.sh scripts/demo.sh
./scripts/build.sh
# Or, if make is available:
make
```

All 5 binaries are produced in `bin/` (git-ignored): `ilcde`, `ilcde_tests`, `test_phase2`, `test_phase3`, and `test_system`.

### One-Command Automated 4-Act Demo

Runs the SRS Section 1.2 walkthrough, SHA-256 lossless round-trip proof, live `ConsoleMenu` DSA CRUD showcase, 4-dataset Baseline-vs-Intelligent benchmark matrix, and all **48,119 automated assertions**:

**Windows (PowerShell):**
```powershell
.\scripts\demo.ps1
```

**Linux / macOS (Bash):**
```bash
./scripts/demo.sh
```

---

## Interactive Menu-Driven Console UI

Launch the validated menu-driven UI (no arguments or `menu`):

```powershell
.\bin\ilcde.exe
# or
.\bin\ilcde.exe menu
```

| Option | Feature |
|---|---|
| `1` | Compress a log file (Intelligent or Baseline mode, optional top-N template ranking) |
| `2` | Decompress an `.ilcde` archive with dual CRC32 integrity verification |
| `3` | Inspect archive metadata in **O(1)** time (reads 48-byte header only) |
| `4` | Compare Baseline (Raw LZ77) vs. Intelligent (ILCDE) compression on any log file |
| `5` | Verify two files byte-for-byte |
| `6` | **DSA Operations Explorer** — live Insert, Search, Update, Delete (`HashTable` + `LinkedList`), Traverse & Rank (`merge_sort`), FIFO `Queue` file loading, LIFO `Stack` history, and bucket load-factor stats |
| `7` | View Data Structure Justifications & Time/Space Complexity Analysis |
| `0` | Exit |

All prompts use strict `getline()`-based validation — empty lines, non-numeric text, out-of-range integers, missing files, and EOF are handled safely without crashes or infinite input loops.

---

## Direct CLI Reference

```text
ilcde                                                        # Launch interactive menu
ilcde menu                                                   # Launch interactive menu
ilcde compress <input.log> <output.ilcde> [--baseline] [--top N]
ilcde decompress <input.ilcde> <output.log>
ilcde stats <input.ilcde>
ilcde compare <input.log>
ilcde verify <file_a> <file_b>
ilcde --version | -v
ilcde --help | -h
```

Examples:
```powershell
.\bin\ilcde.exe compress datasets\04_mixed_realistic.log bin\mixed.ilcde --top 5
.\bin\ilcde.exe stats bin\mixed.ilcde
.\bin\ilcde.exe decompress bin\mixed.ilcde bin\mixed.restored.log
.\bin\ilcde.exe verify datasets\04_mixed_realistic.log bin\mixed.restored.log
.\bin\ilcde.exe compare datasets\01_highly_repetitive.log
```

---

## Custom Data Structures & Design Justification

| Data Structure | File | Why Selected | Typical Complexity |
|---|---|---|---|
| `DynamicArray<T>` | `include/ds/dynamic_array.hpp` | Cache-friendly contiguous heap storage for log entries, templates, parameters, and LZ77 hash arrays. | Access `O(1)`, push `O(1)` amort., Space `O(n)` |
| `LinkedList<T>` | `include/ds/linked_list.hpp` | Dynamic separate-chaining buckets inside `HashTable`; avoids shifting elements on collision or delete. | Insert `O(1)`, Search/Delete `O(k)` chain |
| `HashTable` | `include/ds/hash_table.hpp` | Concrete non-template `string -> int` map (64-bit FNV-1a + full key comparison) for fast, collision-safe exact/template deduplication. | Insert/Find/Erase `O(1)` avg, Rehash `O(n)` |
| `Queue<T>` | `include/ds/queue.hpp` | Circular ring buffer preserving strict FIFO log ordering from `InputHandler` to `Preprocessor`. | Enqueue `O(1)` amort., Dequeue `O(1)` |
| `Stack<T>` | `include/ds/stack.hpp` | Array-backed LIFO stack recording recent DSA Explorer operations and supporting traversal helpers. | Push `O(1)` amort., Pop/Top `O(1)` |
| `merge_sort<T>` | `include/ds/merge_sort.hpp` | Deterministic worst-case `O(T log T)` stable sort for ranking recurring templates by frequency. | Best/Avg/Worst `O(T log T)`, Aux `O(T)` |

---

## Benchmark Summary (Verified on `g++ 15.2.0 -O3`)

| Dataset | Raw Size | Dedup IR | Baseline (Raw LZ77) | Intelligent (ILCDE) | Dedup Rate | Comparison |
|---|---:|---:|---:|---:|---:|---|
| `01_highly_repetitive.log` | 114,657 B | 2,052 B | 1,839 B (62.35×) | **504 B (227.49×)** | 99.63% | **72.6% smaller** than Raw LZ77 |
| `02_template_variables.log` | 92,591 B | 43,791 B | 20,622 B (4.49×) | **20,276 B (4.57×)** | 99.17% | **1.7% smaller** than Raw LZ77 |
| `03_mostly_unique.log` | 36,028 B | 36,420 B | **11,852 B (3.04×)** | 12,923 B (2.79×) | 0.00% | +9.0% metadata overhead (expected per SRS 9.4) |
| `04_mixed_realistic.log` | 136,368 B | 52,294 B | 19,489 B (7.00×) | **18,857 B (7.23×)** | 94.80% | **3.2% smaller** than Raw LZ77 |

- **Large Stress Test (`TC-08`, 40,000 lines):** `2,236,000 B` compressed to `2,664 B` (**839.34×**, **99.88% saved**, **37.27 MB/s** compress, **54.08 MB/s** decompress).
- **Automated Test Suite:** **48,119 / 48,119 assertions passed (0 failed)** across `ilcde_tests` (47,530), `test_phase2` (276), `test_phase3` (176), and `test_system` (137 — Normal / Boundary / Invalid-Input).

See [docs/TEST_REPORT.md](docs/TEST_REPORT.md) for full complexity derivations, `TC-01..TC-10` verification tables, and empirical overhead analysis.

---

## Project Structure

```text
ilcde/
├── include/
│   ├── ds/          # DynamicArray, LinkedList, HashTable, Queue, Stack, merge_sort
│   ├── core/        # types, InputHandler, Preprocessor, PatternDeduplicator, IRSerializer, LZ77Engine, BinaryFormat, CompressionEngine
│   └── cli/         # BenchmarkRunner, CLIApp, ConsoleMenu
├── src/             # Implementations for core, cli, and main.cpp
├── tests/           # test_ds.cpp, test_phase2.cpp, test_phase3.cpp, test_system.cpp
├── datasets/        # 00_srs_example.log .. 04_mixed_realistic.log
├── scripts/         # build.ps1, build.sh, demo.ps1, demo.sh
├── docs/            # ARCHITECTURE.md, TEST_REPORT.md
├── Makefile         # POSIX build rules
├── SRS.md           # Software Requirements Specification
├── flow.md          # Concise processing and data-structure workflow
├── presentation.md  # Six-slide instructor-facing project summary
├── AGENTS.md        # Persistent coding style & workflow rules
└── status.md        # SDLC log, timestamps, verification & issues/solutions log
```

---

## Documentation Links
- [SRS.md](SRS.md) — Software Requirements Specification (`FR-01`..`FR-14`, `NFR-01`..`NFR-07`, `TC-01`..`TC-10`)
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — System design, 48-byte binary format, and `0x1F` sentinel encoding
- [docs/TEST_REPORT.md](docs/TEST_REPORT.md) — DS justification matrix, complexity analysis, test results, and benchmark findings
- [flow.md](flow.md) — Concise application workflow and SRS coverage note
- [presentation.md](presentation.md) — Six-slide academic project overview
- [status.md](status.md) — Full SDLC progress log, commit history, and Issues/Problems/Solutions log
