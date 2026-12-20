# ILCDE Formal Test Report, Complexity Analysis & Benchmarking Summary

**Project:** Intelligent Log Compression and Deduplication Engine (`ILCDE v1.0.0`)  
**Compiler & Flags:** `g++ 15.2.0` (MSYS2 / MinGW-w64) with `-std=c++17 -O3 -Wall -Wextra -Werror -Iinclude`  
**Build Status:** 0 errors, 0 warnings across all 5 targets (`ilcde`, `ilcde_tests`, `test_phase2`, `test_phase3`, `test_system`)  
**Overall Test Result:** **48,119 / 48,119 assertions passed (0 failed)**

---

## 1. Data Structure Appropriateness & CRUD/Traversal Justification

This section documents why each custom C++17 data structure in `include/ds/` was selected over alternatives and where **Insertion, Searching, Updating, Deletion, and Traversal** are demonstrated in the codebase (including the live interactive **DSA Operations Explorer**, Menu Option `6`).

| Data Structure | Why Appropriate for ILCDE | Alternative Rejected & Why | Live Operations Demonstrated |
|---|---|---|---|
| **`DynamicArray<T>`** (`include/ds/dynamic_array.hpp`) | Stores variable-length log entry lists, normalized templates, extracted parameter pools, IR byte buffers, and LZ77 hash arrays contiguously in heap memory for cache-friendly `O(1)` random access and minimal pointer overhead. | `LinkedList<T>` alone lacks `O(1)` indexing needed by LZ77 window offsets, binary serialization, and `merge_sort`. | **Insert** (`push_back`), **Search/Access** (`operator[]`), **Update** (in-place slot/count update), **Traverse** (index loop), **Clear/Resize**. |
| **`LinkedList<T>`** (`include/ds/linked_list.hpp`) | Implements separate-chaining buckets inside `HashTable`. When multiple normalized templates hash to the same bucket, nodes link dynamically without shifting contiguous elements or triggering premature full-table rebuilds. | Open addressing complicates arbitrary deletion (requiring tombstones) and degrades under clustered log strings. | **Insert** (push_front/back node), **Search** (node walk), **Delete** (unlink node via `HashTable::erase`), **Traverse** (`get_head()` walk). |
| **`HashTable`** (`include/ds/hash_table.hpp`, non-template `string -> int`) | Concrete `string -> int` hash map using 64-bit FNV-1a hashing, separate chaining via `LinkedList`, dynamic rehashing on load factor, and **explicit full-key string equality checks** to guarantee zero false deduplication even under forced hash collisions (`SRS FR-05`). | Linear scan over a template dictionary takes `O(N * T)` instead of `O(N)`; BST/AVL adds `O(log T)` overhead per log line with no need for range queries during lookup. | **Insert** (`insert_or_assign`), **Search** (`try_get`), **Update** (frequency increment / overwrite), **Delete** (`erase` via chain unlink), **Traverse** (bucket & load-factor stats). |
| **`Queue<T>`** (`include/ds/queue.hpp`) | Circular ring buffer enforcing strict **FIFO** ordering as `InputHandler` feeds raw log entries into `Preprocessor`, matching real-world chronological log ingestion (`SRS FR-02`). | Array front-removal shifts all remaining entries in `O(n)`; a stack reverses log chronology. | **Insert** (`enqueue`), **Delete/Consume** (`dequeue`), **Search/Peek** (`front`), **Traverse** (drain loop in `InputHandler` & Explorer Option `6`). |
| **`Stack<T>`** (`include/ds/stack.hpp`) | Array-backed **LIFO** container tracking the most recent operations inside the interactive DSA Operations Explorer and supporting non-destructive history inspection (`SRS Sec 6.1.E`). | A queue surfaces oldest events first rather than most recent actions. | **Insert** (`push`), **Delete/Consume** (`pop_value`), **Search/Peek** (`top`), **Traverse** (non-destructive copy-pop print in Explorer Option `5`). |
| **`merge_sort<T>`** (`include/ds/merge_sort.hpp`) | Guarantees worst-case `O(T log T)` time and **stability** when ranking recurring log templates by descending frequency (`SRS Sec 6.1.D`), preserving insertion order on frequency ties. | Insertion/Bubble sort degrade to `O(T^2)`; Quicksort can degrade to `O(T^2)` on adversarial frequency distributions and is unstable. | **Traverse & Rank** (sorts `DynamicArray<TemplateRankItem>` in both `PatternDeduplicator::print_top_templates` and Explorer Option `5`). |

---

## 2. Time & Space Complexity Analysis

Let:
- $N$ = total input size in bytes
- $E$ = number of log lines (entries)
- $T$ = number of unique templates ($T \le E$)
- $k$ = chain length of a `HashTable` bucket ($k \approx \alpha \le 0.75$ under normal load)
- $M$ = serialized IR byte length
- $W$ = LZ77 sliding window size (`32,768` bytes)
- $C_{\max}$ = LZ77 maximum hash-chain probe depth (`64`)

### 2.1 Custom Data Structures (`include/ds/`)

| Data Structure | Insert | Search | Update | Delete | Traverse / Sort | Space |
|---|---|---|---|---|---|---|
| `DynamicArray<T>` | `O(1)` amortized (`O(n)` resize) | `O(1)` by index, `O(n)` by value | `O(1)` by index | `O(1)` back / `O(n)` mid | `O(n)` | `O(n)` |
| `LinkedList<T>` | `O(1)` head/tail | `O(k)` | `O(k)` | `O(k)` | `O(k)` | `O(n)` |
| `HashTable` (FNV-1a + chaining) | `O(1)` avg, `O(n)` worst/rehash | `O(1)` avg, `O(n)` worst | `O(1)` avg, `O(n)` worst | `O(1)` avg, `O(n)` worst | `O(buckets + n)` | `O(buckets + n)` |
| `Queue<T>` (circular buffer) | `O(1)` amortized | `O(1)` front peek | N/A (FIFO) | `O(1)` dequeue | `O(n)` | `O(n)` |
| `Stack<T>` (array-backed) | `O(1)` amortized | `O(1)` top peek | N/A (LIFO) | `O(1)` pop | `O(n)` | `O(n)` |
| `merge_sort<T>` | — | — | — | — | Best/Avg/Worst `O(T log T)` | `O(T)` auxiliary |

### 2.2 Core Compression & Integrity Pipeline (`include/core/`)

| Stage / Module | Algorithm / Mechanism | Time Complexity | Space Complexity |
|---|---|---|---|
| **`InputHandler`** | Binary-mode byte reader/writer with 2-bit `LineEnding` preservation (`NONE`/`LF`/`CRLF`/`CR`) | `O(N)` | `O(N)` |
| **`Preprocessor`** | Deterministic single-pass character FSM (`{TIME}`, `{UUID}`, `{IP}`, `{HEX}`, `{ID}` + `0x1F` escape sentinel; no `std::regex`) | `O(N)` | `O(N)` |
| **`PatternDeduplicator`** | Dual `HashTable` (Tier-1 exact-line + Tier-2 template dict) + contiguous `param_pool` + `merge_sort` ranking | `O(N)` avg dedup + `O(T log T)` ranking | `O(N)` |
| **`IRSerializer`** | `"IR\x01"` magic, unsigned LEB128 VarInts, compact 1-byte record descriptors (`ref_id >= 16` continuation) | `O(M)` | `O(M)` |
| **`LZ77Engine`** | 32 KB sliding window, 3-byte trigram hash chain (`head[]`/`prev[]`, cap `64`), 8-item flag-bitmask framing | `O(N)` typical, `O(N * 64)` worst | `O(N + W)` |
| **`BinaryFormat`** | 48-byte little-endian `"ILCD"` header + IEEE 802.3 CRC32 lookup table (`0xEDB88320U`) | `O(N)` verify/write; **`O(1)` header-only `stats`** | `O(1)` table (`256 * 4 B`) |
| **`CompressionEngine`** | Dual-gate orchestration (Gate 1: `payload_crc32` before unpack; Gate 2: `original_size`, `entry_count`, `original_crc32` before write) | `O(N + T log T)` compress, `O(N)` decompress | `O(N + W)` |

---

## 3. Verification Matrix — Normal, Boundary & Invalid-Input Scenarios

### 3.1 Summary Across All 4 Test Binaries

| Binary | Scope | Assertions Passed | Failed | Status |
|---|---|---:|---:|---|
| `bin/ilcde_tests.exe` | Phase 1: `DynamicArray`, `LinkedList`, `HashTable` (FNV-1a + collisions), `Queue`, `Stack`, `merge_sort` | **47,530 / 47,530** | 0 | PASS |
| `bin/test_phase2.exe` | Phase 2: `InputHandler`, `Preprocessor`, `PatternDeduplicator`, `IRSerializer` (12 suites) | **276 / 276** | 0 | PASS |
| `bin/test_phase3.exe` | Phase 3: `LZ77Engine`, `BinaryFormat`, `CompressionEngine` (13 suites) | **176 / 176** | 0 | PASS |
| `bin/test_system.exe` | Phase 4.3: `TC-01..TC-10` + CLI + `ConsoleMenu` CRUD (12 suites: Normal / Boundary / Invalid-Input) | **137 / 137** | 0 | PASS |
| **Grand Total** | **All Phases (1.1 – 4.3)** | **48,119 / 48,119** | **0** | **PASS** |

### 3.2 `TC-01`..`TC-10` & Rubric Scenario Mapping (`tests/test_system.cpp`)

| Category | Test Case / Suite | Assertions | Result | What Is Verified |
|---|---|---:|---|---|
| **Normal** | `TC-01` Repeated Entries Deduplicated | 8 / 8 | PASS | Identical log entries collapse via Tier-1 `EXACT_DUP` back-references and restore byte-for-byte. |
| **Normal** | `TC-02` Different Timestamps -> Shared Template | 9 / 9 | PASS | ISO-8601, slash date, Apache CLF, Syslog, `HH:MM:SS[.fff]`, and `HH:MM` map to `{TIME}` under one template ID. |
| **Normal** | `TC-03` Different IPs & Variables Preserved | 6 / 6 | PASS | IPv4 addresses, UUIDs, hex values, and numeric IDs normalize cleanly and reconstruct identically. |
| **Normal** | `TC-05` Valid Archive Decompression (Byte-Exact) | 32 / 32 | PASS | Valid `.ilcde` archives across all datasets restore with 0-byte delta and matching CRC32. |
| **Normal** | `TC-10` Baseline vs. Intelligent 4-Dataset Matrix | 16 / 16 | PASS | End-to-end `BenchmarkRunner` comparison across `01`–`04` datasets with temp-file cleanup. |
| **Normal** | Rubric: `ConsoleMenu` CRUD, `Queue`, `Stack` & `merge_sort` | 9 / 9 | PASS | Interactive Option `6` executes Insert, Search, Update, FIFO file load, `merge_sort` ranking, LIFO Stack log, `HashTable` stats, and Delete. |
| **Boundary** | `TC-04` No Repeated Patterns & 1-Byte File | 11 / 11 | PASS | Unique incompressible data stays within the 12.5% flag-bitmask overhead bound (`12.4939%` on 16 KB LCG); 1-byte file round-trips cleanly. |
| **Boundary** | `TC-07` Empty 0-Byte File (Engine + CLI) | 6 / 6 | PASS | 0-byte file produces valid 48-byte `FLAG_EMPTY` archive and restores to 0 bytes cleanly via both Engine and CLI. |
| **Boundary** | `TC-08` Large Repetitive Stress (~2.2 MB, 40,000 Lines) | 8 / 8 | PASS | Compresses `2,236,000 B` -> `2,664 B` (`839.34x`) at **37.27 MB/s** compress / **54.08 MB/s** decompress with exact restore. |
| **Boundary** | `TC-09` Unusual Chars, Sentinels & Mixed Endings | 4 / 4 | PASS | Literal `{IP}`, `0x1F`, `\0` bytes, missing final newline, and mixed `LF`/`CRLF`/`CR` endings restore with 0-byte delta. |
| **Invalid-Input** | `TC-06` Corrupted Archive Rejection (Gate 1 & Gate 2) | 16 / 16 | PASS | Mutated magic, version, header fields, truncated payload, payload bit-flip, and mismatched original CRC32 are rejected before writing corrupt output. |
| **Invalid-Input** | Rubric: Invalid CLI Flags & Menu Input Recovery | 12 / 12 | PASS | Rejects unknown commands, `--top abc`, missing paths with exit code `1`; `ConsoleMenu` recovers cleanly from `""`, `"abc"`, `"-5"`, `"99"`, and piped EOF. |

---

## 4. Empirical Benchmarking & Metadata Overhead Analysis

### 4.1 Metrics & Formulas (SRS Section 9.3)

- **Compression Ratio (`CR`):** `Original Bytes / Archive Bytes` (includes 48-byte `.ilcde` header)
- **Space Saved (`SS%`):** `100 * (Original Bytes - Archive Bytes) / Original Bytes`
- **Deduplication Rate (`DR%`):** `100 * (E - R) / E`, where `E = total_entries` and `R = unique_templates` (so `E - R == exact_dup_count + template_repeat_count`)

### 4.2 Four-Dataset `TC-10` Comparison Matrix

| Dataset | Lines | Raw Size | Dedup IR Size | Baseline (Raw LZ77) | Intelligent (ILCDE) | Dedup Rate (`DR%`) | Delta vs. Baseline |
|---|---:|---:|---:|---:|---:|---:|---|
| `01_highly_repetitive.log` | 1,600 | 114,657 B | 2,052 B | 1,839 B (62.35×) | **504 B (227.49×)** | 99.63% | **-1,335 B (72.6% smaller)** |
| `02_template_variables.log` | 1,200 | 92,591 B | 43,791 B | 20,622 B (4.49×) | **20,276 B (4.57×)** | 99.17% | **-346 B (1.7% smaller)** |
| `03_mostly_unique.log` | 400 | 35,628 B | 36,420 B | **11,850 B (3.01×)** | 12,923 B (2.76×) | 0.00% | +1,073 B (+9.1% overhead) |
| `04_mixed_realistic.log` | 2,000 | 136,368 B | 52,294 B | 19,489 B (7.00×) | **18,857 B (7.23×)** | 94.80% | **-632 B (3.2% smaller)** |

### 4.3 Additional Verified Empirical Measurements

| Scenario | Raw Size | Baseline (Raw LZ77) | Intelligent (ILCDE) | Notes |
|---|---:|---:|---:|---|
| `TC-08` 40,000-line stress test | 2,236,000 B | — | **2,664 B (839.34×, 99.88% saved)** | 37.27 MB/s compress, 54.08 MB/s decompress |
| 1,000-line 5-template log (`test_phase3`) | 51,000 B | 1,138 B (44.82×) | **757 B (67.37×, DR=99.50%)** | **33.5% smaller** than Raw LZ77 |
| 500-line CLI smoke sample | 23,500 B | 717 B (32.78×) | **599 B (39.23×, DR=99.20%)** | **16.46% smaller** than Raw LZ77 |
| 100-line IR pre-LZ77 check (`test_phase2`) | 6,790 B | — | IR only: **2,847 B** | **58.07% reduction** before LZ77 runs |
| 200-line single-template log (`test_phase3`) | 13,510 B | **1,509 B** | 1,534 B | +25 B IR prefix overhead (tiny uniform sample) |
| 16 KB random/LCG incompressible (`TC-04`) | 16,384 B | 18,431 B (raw LZ77) | — | **12.4939% overhead** (within 12.5% theoretical cap) |

### 4.4 Transparent Analysis of Metadata Overhead (SRS Section 9.4)

Empirical testing confirms exactly when intelligent deduplication outperforms raw LZ77 — and when it carries minor overhead:

1. **High Win on Repetitive & Multi-Template Logs (`01`, `02`, `04`, `TC-08`):** Exact duplicates collapse to 1-byte `EXACT_DUP` descriptors and repeated templates collapse to 1-byte template IDs with contiguous parameter pools. Because `01_highly_repetitive.log` spans far beyond a single 32 KB LZ77 window, ILCDE achieves **227.49×** (**72.6% smaller** than Raw LZ77).
2. **Expected Small Overhead on Unique / Tiny Single-Template Logs (`03_mostly_unique.log`, 200-line sample):** When `DR = 0.00%`, `IRSerializer` cannot amortize its `"IR\x01"` header, template dictionary, per-record descriptor bytes, and LEB128 parameter length prefixes. On `03_mostly_unique.log`, Intelligent mode is **+9.1% larger** (`12,923 B` vs `11,850 B`), and on the tiny 200-line single-template sample it is **+25 B larger** (`1,534 B` vs `1,509 B`).
3. **Worst-Case Incompressible Bound:** Thanks to 8-item flag-bitmask framing, LZ77 never suffers textbook 3×–4× `(offset, length, next_char)` triple inflation; measured expansion on 16 KB pseudo-random data is **12.4939%**, strictly below the theoretical `12.5%` ceiling.
