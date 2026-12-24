# ILCDE v2.0.0 — C++17 Log Processing, Deduplication & Compression Engine

**ILCDE** (Intelligent Log Compression and Deduplication Engine) is a zero-dependency **C++17** library, CLI utility, and browser interface for high-throughput streaming log analysis, multi-format parsing, two-tier template deduplication, and lossless `.ilcde` binary compression with dual IEEE 802.3 CRC32 verification.

> **Zero External Dependencies.** Every container (`DynamicArray`, `LinkedList`, `HashTable`, `Queue`, `Stack`), sorter (`merge_sort`), multi-format log parser, streaming chunk reader, tokenizer, LZ77 compressor, and CRC32 integrity checker is implemented from scratch in C++17.

---

## 1. Problem Statement

Production server logs grow quickly and contain massive structural repetition (identical heartbeats, recurring error templates with changing timestamps/IPs/IDs). Naïve processing tools either:
- Load entire files into memory simultaneously (causing high peak RAM on large logs), or
- Apply general-purpose byte compression alone without exploiting log template structure, or
- Lack lossless round-trip guarantees across Windows/Unix line endings (`CRLF`/`LF`/`CR`/missing EOF newline).

ILCDE solves these problems with a **bounded-memory streaming analyzer** for arbitrarily large logs (`1M+` lines in a single execution) and a **byte-exact intelligent deduplication + LZ77 compression engine** backed by CRC32 integrity gates.

---

## 2. Key Features

- **Bounded-Memory Streaming Analysis (`StreamingLogProcessor`):** Fixed-size chunked binary I/O (default `256 KB`), internal batching (`4,096` lines), cross-chunk CRLF reassembly, long-line truncation safety, progress callbacks, and graceful mid-stream cancellation.
- **Multi-Format Log Parsing (`LogParser`):** Auto-detects **Bracketed**, **ISO-8601**, **Syslog**, **Key-Value**, **JSON Lines**, and **Plain Text** formats with zero `std::regex` overhead.
- **Real-World Record Handling:** Severity classification (`TRACE`–`FATAL`), multiline continuation merging (`at `, `Caused by:`, `Traceback`, indented lines), malformed/missing-field flagging, duplicate detection, filtering (`--min-severity`, `--query`, `--source`, `--malformed`, `--duplicates`), and stable field sorting.
- **Two-Tier Deduplication & Lossless Compression:** Exact-line back-references (`EXACT_DUP`), escape-safe template extraction (`{TIME}`, `{UUID}`, `{IP}`, `{HEX}`, `{ID}` via `0x1F` sentinel bytes), compact LEB128 IR, 32 KB trigram hash-chain LZ77, and 48-byte dual-CRC32 `.ilcde` archives.
- **Reusable C++17 Library Package:** Installable CMake target (`ilcde::ilcde_core`), umbrella header (`<ilcde/ilcde.hpp>`), consumer example, and cross-platform CI (`.github/workflows/ci.yml`).
- **Clean, Real-File GUI (`web/`):** Upload real `.log`/`.txt` files, run compression/decompression, inspect `.ilcde` headers and CRC32 gates, and search/manage templates — free of dummy showcase generators or complexity tables.

---

## 3. Architecture Overview

```text
Streaming Analysis Pipeline (O(chunk + line_cap) memory):
  .log / .txt --> Chunked Binary Reader (256 KB, pending_cr + carry buffer)
              --> LogParser (auto-detect: JSON / Bracketed / ISO / Syslog / KV / Plain)
              --> Multiline Merge + Duplicate HashTable + FilterCriteria
              --> O(1) LogAggregateStats + Optional Callback / Stable merge_sort

Intelligent Compression Pipeline:
  .log / .txt --> InputHandler (binary-exact read + 2-bit LineEnding tag)
              --> PatternDeduplicator (Tier-1 Exact Dup + Tier-2 Template Dict)
              --> IRSerializer ("IR\x01", LEB128 VarInts, contiguous param pool)
              --> LZ77Engine (32 KB sliding window, trigram hash chain, 8-item bitmask)
              --> BinaryFormat (48-byte "ILCD" header + dual IEEE 802.3 CRC32)
              --> .ilcde archive
```

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the exact 48-byte `.ilcde` header specification and sentinel encoding.

---

## 4. Repository Structure

```text
ilcde/
├── include/
│   ├── ilcde/ilcde.hpp          # Public umbrella header for library consumers
│   ├── ds/                      # DynamicArray, LinkedList, HashTable, Queue, Stack, merge_sort
│   ├── core/                    # version, types, log_record, streaming_processor, input_handler,
│   │                            # preprocessor, deduplicator, ir_serializer, lz77, binary_format, engine
│   └── cli/                     # benchmark, cli_app, console_menu
├── src/                         # Implementations + main.cpp
├── examples/consumer_example.cpp# Standalone C++ library consumer example
├── tests/                       # test_ds, test_phase2, test_phase3, test_streaming, test_system, bench_algorithms
├── datasets/                    # Sample log datasets
├── web/                         # Real-file browser interface (index.html, styles.css, app.js)
├── cmake/ilcdeConfig.cmake.in   # CMake package config template
├── .github/workflows/ci.yml     # Linux GCC, ASan/UBSan, and Windows MSVC CI
├── scripts/                     # build.ps1, build.sh, demo.ps1, demo.sh
├── CMakeLists.txt               # Installable CMake library/CLI/test configuration
├── Makefile                     # POSIX GNU Make rules
├── LICENSE                      # MIT License
└── status.md                    # Timestamped SDLC log & Issues/Solutions log
```

---

## 5. Supported Log Formats

| Format Flag | Example | Extracted Fields |
|---|---|---|
| `bracketed` | `[10:01:00] ERROR Connection timeout at server 192.168.1.10` | timestamp, severity, message |
| `iso` | `2026-12-25T10:02:00Z WARN Disk almost full` | timestamp, severity, message |
| `syslog` | `Dec 25 10:03:00 host1 sshd: Connection error from 10.0.0.5` | timestamp, source (`host/proc`), inferred severity, message |
| `kv` | `ts=2026-12-25T10:04:00Z level=DEBUG source=auth msg="Token refreshed"` | timestamp, severity, source, message |
| `json` | `{"timestamp":"...","level":"FATAL","source":"db","message":"Crash"}` | timestamp, severity, source, message |
| `plain` | Any unstructured line | best-effort severity, `missing_fields` flag |
| `auto` | Default — inspects each line automatically | mixed-format files supported |

Malformed lines (e.g., truncated JSON, unterminated quotes, or lines exceeding `max_line_bytes`) are flagged (`malformed = true`) without crashing or silently dropping records.

---

## 6. Build & Installation

### CMake (Recommended for Linux / macOS / Windows with CMake >= 3.16)
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
cmake --install build --prefix /usr/local
```

Build as a shared library:
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
cmake --build build -j
```

### Windows PowerShell (Direct `g++` — no CMake required)
```powershell
.\scripts\build.ps1
```

### Linux / macOS Bash / Make
```bash
./scripts/build.sh
# or
make && make test
```

---

## 7. CLI & GUI Usage

### Direct CLI Commands
```bash
# Streaming analysis (handles 1M+ lines in a single execution)
ilcde analyze app.log --min-severity WARN --sort severity --desc --limit 20 --progress
ilcde analyze app.log --format json --malformed
ilcde analyze app.log --query "timeout" --source db --duplicates

# Compression & lossless verification
ilcde compress app.log app.ilcde --top 10
ilcde compress app.log app.baseline.ilcde --baseline
ilcde stats app.ilcde
ilcde decompress app.ilcde restored.log
ilcde verify app.log restored.log
ilcde compare app.log

# Interactive console menu & version
ilcde
ilcde --version
```

### Browser GUI (`web/index.html`)
Open `web/index.html` in a modern browser to upload real `.log`/`.txt` files, compress and compare Intelligent vs. Baseline results with a progress bar, open/verify `.ilcde` archives (48-byte header inspection + CRC32 gates + SHA-256), and search/manage extracted templates.

---

## 8. C++ Library Integration

After installing ILCDE via CMake, link against `ilcde::ilcde_core`:

```cmake
find_package(ilcde REQUIRED)
add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE ilcde::ilcde_core)
```

```cpp
#include <ilcde/ilcde.hpp>

using namespace ilcde;

LogParseConfig cfg;
LogFilterCriteria filter;
filter.min_severity = SEV_WARN;
StreamOptions opts;
LogAggregateStats stats;
DynamicArray<LogRecord> matched;
string err;

StreamingLogProcessor::analyze_file("server.log", cfg, filter, opts, stats, err, &matched);
```

See [examples/consumer_example.cpp](examples/consumer_example.cpp) for a complete runnable example.

---

## 9. Large-File Processing Investigation

Investigation of the reported **10,000-line execution limitation** showed:
- **No hardcoded 10,000-line limit exists** anywhere in the C++ core, CLI, or `web/app.js` (`TC-08` already processes `40,000` lines).
- The real scalability weakness was that `InputHandler` and `CompressionEngine` previously held full `raw_bytes`, `entries`, `stream`, `ir_bytes`, `compressed_payload`, and `archive_bytes` simultaneously in memory.
- **Improvements implemented in v2.0.0:**
  1. Early buffer release in `CompressionEngine` (`string().swap(...)`) and `InputHandler::count_lines()` to eliminate redundant allocations.
  2. Exact `reserve(count_lines(raw_bytes))` in `InputHandler::parse_bytes_to_entries`.
  3. True bounded-memory chunked **`StreamingLogProcessor`** (256 KB read chunks, bulk-span `carry.append(...)`, split-CRLF handling, progress callbacks, cancellation).

---

## 10. Algorithm Selection & Complexity Analysis

### Selected Data Structures & Algorithms

| Component | Selection | Time Complexity | Space Complexity | Why Chosen |
|---|---|---|---|---|
| Contiguous Storage | `DynamicArray<T>` (`std::vector`-like) | `O(1)` index, `O(1)` amort. push | `O(n)` | Cache locality for sequential log scans, `merge_sort`, and LZ77 arrays. |
| Bucket Chaining | `LinkedList<T>` | `O(1)` insert, `O(k)` scan/unlink | `O(n)` | Separate chaining inside `HashTable` without tombstones or shifting. |
| Exact / Template Index | `HashTable` (64-bit FNV-1a + full key compare) | `O(1)` avg, `O(n)` worst | `O(buckets + n)` | Fast deduplication with zero false positives under collisions. |
| FIFO Ingestion | `Queue<T>` (ring buffer) | `O(1)` amort. push/pop | `O(n)` | Preserves strict chronological entry order. |
| General Sorting | `merge_sort<T>` | Best/Avg/Worst `O(n log n)` | `O(n)` aux | Deterministic worst-case guarantee and **strict stability** on ties. |
| Bounded Severity Sort | Counting Sort (`K = 7`) | `O(n + K)` | `O(n + K)` | Benchmarked **18.5× faster** than `merge_sort` for fixed severity keys. |
| Streaming Parser | Bulk-span chunked scan + deterministic FSM | `O(N)` | `O(chunk + line_cap)` | Zero `std::regex` backtracking; handles arbitrarily large files. |
| Entropy Stage | 32 KB trigram hash-chain LZ77 (cap 64) | `O(N)` typical | `O(N + 32 KB)` | 8-item flag bitmask caps incompressible expansion at `12.5%`. |
| Archive Integrity | IEEE 802.3 CRC32 + 48-byte header | `O(N)` verify, `O(1)` `stats` | `O(1)` (1 KB table) | Rejects corruption before unpacking and before writing output. |

### Why Alternatives Were Rejected
- **Linked List for primary log storage:** Poor CPU cache locality, no `O(1)` random access for LZ77/sorting, and per-node heap overhead.
- **Custom Quicksort:** Worst-case `O(n²)` without introsort fallback and **unstable** (breaks chronological tie order).
- **Ordered Map (`std::map` / RB-Tree) for deduplication:** `O(log T)` per line instead of `O(1)` average; range queries are not needed during dedup lookup.
- **Regular Expressions (`std::regex`):** Unpredictable backtracking latency and large compile-time overhead compared to deterministic character FSMs.
- **Heap Sort for template ranking:** Unstable and worse cache locality than Merge Sort / Introsort.

---

## 11. Verified Benchmark Results

### Environment & Methodology
- **Compiler:** `GCC 15.2.0` (MSYS2/MinGW-w64), `-std=c++17 -O3 -Wall -Wextra -Werror`
- **Repetitions:** 3 runs averaged per sorting algorithm; single deterministic LCG seed (`42`)
- **Streaming Dataset:** Generated ISO-8601 logs (`72–73 B/line`), 256 KB read chunks, `detect_duplicates = false` for `O(1)` RAM

### Sorting Algorithm Benchmark (`N = 50,000` severity keys)

| Algorithm | Avg Time (ms) | Stable | Notes |
|---|---:|---|---|
| **Counting Sort (`K = 7`)** | **0.090 ms** | Yes | Specialized `O(N + K)` winner for bounded severity levels |
| `std::sort` (Introsort) | 0.834 ms | No | Fastest general-purpose comparison sort |
| `std::stable_sort` | 1.274 ms | Yes | Standard library merge-based stable sort |
| `merge_sort<T>` (custom) | 1.661 ms | Yes | Zero-dependency stable sort with deterministic `O(N log N)` |

### Streaming Scale Benchmark (Single Execution, 256 KB Chunks)

| Lines | File Size (B) | Time (ms) | Throughput (MB/s) | Errors Counted |
|---:|---:|---:|---:|---:|
| 1,000 | 72,168 | 0.614 | 112.11 | 200 |
| 9,999 | 721,607 | 2.955 | 232.91 | 2,000 |
| 10,000 | 721,680 | 2.906 | 236.84 | 2,000 |
| 10,001 | 721,750 | 3.411 | 201.80 | 2,000 |
| 50,000 | 3,608,400 | 15.406 | 223.37 | 10,000 |
| 100,000 | 7,216,800 | 29.852 | 230.56 | 20,000 |
| **1,000,000** | **72,168,000** | **313.647** | **219.43** | **200,000** |

### Compression Benchmark Matrix (`TC-10` + `TC-08`)

| Dataset | Raw Size | Baseline (Raw LZ77) | Intelligent (ILCDE) | Dedup Rate | Notes |
|---|---:|---:|---:|---:|---|
| `01_highly_repetitive.log` | 114,657 B | 1,839 B (62.35×) | **504 B (227.49×)** | 99.63% | **72.6% smaller** than Raw LZ77 |
| `02_template_variables.log` | 92,591 B | 20,622 B (4.49×) | **20,276 B (4.57×)** | 99.17% | **1.7% smaller** |
| `03_mostly_unique.log` | 36,028 B | **11,852 B (3.04×)** | 12,923 B (2.79×) | 0.00% | +9.0% metadata overhead (expected) |
| `04_mixed_realistic.log` | 136,368 B | 19,489 B (7.00×) | **18,857 B (7.23×)** | 94.80% | **3.2% smaller** |
| `TC-08` (40,000 lines) | 2,236,000 B | — | **2,664 B (839.34×)** | 99.99% | 114.02 MB/s comp / 166.01 MB/s decomp |

---

## 12. Testing

Run all automated suites:
```powershell
.\bin\ilcde_tests.exe      # 47,530 assertions (DS foundation)
.\bin\test_phase2.exe      # 276 assertions (InputHandler, Preprocessor, Dedup, IR)
.\bin\test_phase3.exe      # 176 assertions (LZ77, BinaryFormat, Engine)
.\bin\test_streaming.exe   # 73 assertions (Streaming, 9999/10000/10001/50k, 7-B chunks, formats, cancel)
.\bin\bench_algorithms.exe # Sorting + 1k..1M line scale benchmarks
.\bin\test_system.exe      # TC-01..TC-10 end-to-end system tests
```

---

## 13. Publishing Roadmap (Not Yet Published)

No packages have been published to external registries. Future publication steps:
1. **GitHub Releases:** Tag `v2.0.0`, attach pre-built Linux/Windows binaries from CI, publish release notes.
2. **vcpkg:** Add `ports/ilcde/portfile.cmake` and `vcpkg.json` referencing the GitHub release tarball and SHA-512 hash; submit PR to `microsoft/vcpkg`.
3. **Conan Center:** Add `conanfile.py` using `CMakeToolchain`/`CMakeDeps` pointing to the tagged release; submit PR to `conan-io/conan-center-index`.
4. **API Docs:** Add a `Doxyfile` to generate HTML documentation from the existing `/* ... */` block comments.

---

## 14. Known Limitations & Future Improvements

- **Compression engine memory:** While `StreamingLogProcessor` is bounded-memory, full `.ilcde` compression still operates per-file in memory (with early buffer release). Future work: block-framed streaming `.ilcde` v2 archives and external merge sort for out-of-core sorting.
- **Duplicate key tracking on streaming:** `StreamingLogProcessor` uses compact `<fnv1a64>:<len>` keys for speed and low memory; full byte-string verification is used in `PatternDeduplicator`.
- **Browser GUI styling:** `web/index.html` loads Tailwind from CDN; the C++ core has zero external dependencies.
- **Local CMake check:** `cmake` is not installed on the current Windows host; CMake builds are validated via GitHub Actions CI.

---

## 15. License

Released under the [MIT License](LICENSE).
