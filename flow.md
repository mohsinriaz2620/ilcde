# ILCDE End-to-End Codebase Workflows & Function Call Guide (`flow.md`)

This document traces **every workflow** in the Intelligent Log Compression and Deduplication Engine (**ILCDE v1.0.0**), showing **which exact file**, **which class/function**, and **which custom data structure method** executes at every step — across both the **C++17 engine (`include/`, `src/`, `tests/`)** and the **Interactive Web Visualizer (`web/`)**.

---

## 0. Master File-to-Module Map

| Layer | Files | Primary Classes / Functions | Role in Workflows |
|---|---|---|---|
| **Custom DSA (`Phase 1`)** | `include/ds/dynamic_array.hpp` | `DynamicArray<T>::push_back`, `reserve`, `resize`, `pop_back`, `operator[]` | Contiguous heap storage for entries, templates, `param_pool`, IR buffers, and LZ77 hash arrays |
| | `include/ds/linked_list.hpp` | `LinkedList<T>::push_back`, `push_front`, `get_head`, `remove_at`, `clear` | Separate-chaining collision lists inside `HashTable` buckets |
| | `include/ds/hash_table.hpp` | `fnv1a_64`, `hash_string_fnv1a`, `HashTable::insert_or_assign`, `try_get`, `find`, `erase`, `rehash` | Concrete non-template `string -> int` dictionary (`64-bit FNV-1a` + full key equality) |
| | `include/ds/queue.hpp` | `Queue<T>::enqueue`, `dequeue`, `front`, `empty` | Circular ring buffer for strict FIFO log ingestion (`FR-02`) |
| | `include/ds/stack.hpp` | `Stack<T>::push`, `pop_value`, `top`, `size` | Array-backed LIFO operation history stack in the DSA Explorer |
| | `include/ds/merge_sort.hpp` | `merge_sort<T>`, `merge_sort_range`, `merge_halves` | Worst-case `O(T log T)` stable sort ranking templates by frequency |
| **Core Pipeline (`Phases 2–3`)** | `include/core/types.hpp` | `LineEnding`, `ParamType`, `SENTINEL_CHAR`, `RawLogEntry`, `NormalizedEntry`, `DedupRecord`, `DeduplicatedStream`, `line_ending_bytes` | Shared binary-exact data structures and `0x1F` sentinel constants |
| | `include/core/input_handler.hpp` `src/input_handler.cpp` | `InputHandler::has_supported_extension`, `read_raw_bytes`, `write_raw_bytes`, `parse_bytes_to_entries`, `read_log_file`, `enqueue_entries`, `entries_to_bytes` | Binary file I/O and lossless 2-bit `LineEnding` (`NONE`/`LF`/`CRLF`/`CR`) preservation |
| | `include/core/preprocessor.hpp` `src/preprocessor.cpp` | `Preprocessor::normalize_entry`, `reconstruct_line`, `format_template_for_display`, `match_timestamp`, `match_uuid`, `match_ipv4`, `match_hex`, `match_number` | Deterministic single-pass variable extraction & `0x1F` sentinel escaping (no `std::regex`) |
| | `include/core/deduplicator.hpp` `src/deduplicator.cpp` | `PatternDeduplicator::deduplicate`, `expand_to_entries`, `get_sorted_template_stats`, `print_top_templates` | Two-tier deduplication (Tier-1 `EXACT_DUP` + Tier-2 template dictionary + contiguous `param_pool`) |
| | `include/core/ir_serializer.hpp` `src/ir_serializer.cpp` | `IRSerializer::serialize`, `deserialize`, `write_varint`, `read_varint` | `"IR\x01"` binary packing with unsigned LEB128 VarInts & 1-byte record descriptors |
| | `include/core/lz77.hpp` `src/lz77.cpp` | `LZ77Engine::compress`, `decompress`, `find_best_match`, `insert_trigram`, `hash_trigram` | 32 KB sliding-window compression with trigram hash chains (`cap 64`) & 8-item flag bitmasks |
| | `include/core/binary_format.hpp` `src/binary_format.cpp` | `BinaryFormat::pack_archive`, `unpack_archive`, `read_header_only`, `parse_header_bytes`, `compute_crc32`, `compute_crc32_str` | 48-byte little-endian `"ILCD"` container and dual IEEE 802.3 CRC32 (`0xEDB88320U`) checks |
| | `include/core/engine.hpp` `src/engine.cpp` | `CompressionEngine::compress_file_intelligent`, `compress_file_baseline`, `decompress_file`, `inspect_archive`, `verify_files_byte_equal` | End-to-end pipeline orchestrator, dual integrity gates, and SRS Section 9.3 metrics |
| **CLI & Menu (`Phase 4`)** | `src/main.cpp` | `main(argc, argv)` | Executable entry point |
| | `include/cli/cli_app.hpp` `src/cli_app.cpp` | `CLIApp::run`, `handle_compress`, `handle_decompress`, `handle_stats`, `handle_compare`, `handle_verify` | Command-line flag validation & subcommand router |
| | `include/cli/benchmark.hpp` `src/benchmark.cpp` | `BenchmarkRunner::compare_file`, `ComparisonResult::print_comparison_table` | Side-by-side Baseline vs. Intelligent round-trip comparator with auto-cleanup |
| | `include/cli/console_menu.hpp` `src/console_menu.cpp` | `ConsoleMenu::run_interactive`, `run_dsa_explorer`, `explorer_insert_line`, `print_ds_justifications_and_complexity` | `getline()`-validated menu UI + live DSA CRUD Explorer |
| **Web Showcase** | `web/index.html`, `web/styles.css`, `web/app.js` | `initBrowserApp`, `runFullPipeline`, `compressRawBytesIntelligent`, `decompressArchiveBytes`, `dsaInsertLine`, `generateSyntheticLogs` | Bit-for-bit `.ilcde`-compatible browser engine & 4-tab visual dashboard |

---

## Workflow 1 — Program Startup & CLI Dispatch

When `bin/ilcde.exe` starts, control flows from `main()` into the subcommand router:

```mermaid
flowchart LR
    A["src/main.cpp :: main(argc, argv)"] --> B["src/cli_app.cpp :: CLIApp::run(argc, argv)"]
    B -->|"argc < 2 or 'menu'"| C["ConsoleMenu::run_interactive()"]
    B -->|"'compress'"| D["handle_compress()"]
    B -->|"'decompress'"| E["handle_decompress()"]
    B -->|"'stats'"| F["handle_stats()"]
    B -->|"'compare'"| G["handle_compare()"]
    B -->|"'verify'"| H["handle_verify()"]
    B -->|"'--version' / '--help'"| I["print_version() / print_usage()"]
```

### Function-by-Function Breakdown
1. **`src/main.cpp` -> `main(int argc, char* argv[])`:**
   - Immediately delegates `argc` and `argv` to `CLIApp::run(argc, argv)` and returns its integer exit code (`0` on success, `1` on validation or runtime error).
2. **`src/cli_app.cpp` -> `CLIApp::run(int argc, char* argv[])`:**
   - If `argc < 2` or `argv[1]` is `"menu"` / `"--menu"`, calls `ConsoleMenu::run_interactive()` (`src/console_menu.cpp`).
   - Otherwise matches `argv[1]` against `"compress"`, `"decompress"`, `"stats"`, `"compare"`, `"verify"`, `"--version"`, or `"--help"`. Unknown commands print an error to `cerr`, call `CLIApp::print_usage()`, and return `1`.
3. **`src/cli_app.cpp` -> `parse_non_negative_size(text, out_value)`:**
   - Called by `handle_compress()` whenever `--top N` is passed. Checks every character digit-by-digit (`'0'..'9'`) with an overflow cap (`1,000,000`) so inputs like `--top abc` or `--top -5` fail cleanly without crashing.

---

## Workflow 2 — Intelligent Log Compression (`ilcde compress <input.log> <output.ilcde> [--top N]`)

This is ILCDE's core pipeline (`Dedup + IR + LZ77 + 48-B Container`).

```mermaid
flowchart TD
    S1["1. cli_app.cpp :: handle_compress()"] --> S2["2. engine.cpp :: CompressionEngine::compress_file_intelligent()"]
    S2 --> S3["3. input_handler.cpp :: has_supported_extension() + read_raw_bytes() + parse_bytes_to_entries()"]
    S3 --> S4["4. binary_format.cpp :: compute_crc32_str(raw_bytes)"]
    S4 --> S5["5. deduplicator.cpp :: PatternDeduplicator::deduplicate()"]
    S5 --> S5A["Tier 1: hash_table.hpp :: exact_line_table.try_get() / insert_or_assign()"]
    S5 --> S5B["Tier 2: preprocessor.cpp :: Preprocessor::normalize_entry() + template_table"]
    S5B --> S6["6. ir_serializer.cpp :: IRSerializer::serialize()"]
    S6 --> S7["7. lz77.cpp :: LZ77Engine::compress()"]
    S7 --> S8["8. binary_format.cpp :: BinaryFormat::pack_archive()"]
    S8 --> S9["9. input_handler.cpp :: write_raw_bytes() + engine.cpp :: populate_derived_metrics()"]
    S9 --> S10["10. deduplicator.cpp :: print_top_templates() -> merge_sort.hpp :: merge_sort()"]
```

### Step-by-Step Function & File Trace

1. **CLI Validation (`src/cli_app.cpp` -> `handle_compress`):**
   - Extracts `input_path`, `output_path`, `--baseline` (`false`), and `--top N` (default `5`).
   - Calls `CompressionEngine::compress_file_intelligent(input_path, output_path, &stats, err, &stream)`.

2. **Extension Check & Binary File Read (`src/engine.cpp` -> `src/input_handler.cpp`):**
   - `InputHandler::has_supported_extension(input_path)` verifies `.log` or `.txt` (case-insensitive).
   - `InputHandler::read_raw_bytes(input_path, raw_bytes, out_error)` opens the file with `ios::binary | ios::ate`, allocates exact byte size, and reads raw bytes without stripping `\r` or `\0`.
   - *Empty-file shortcut (`TC-07`):* If `raw_bytes.empty()`, skips stages 3–6 and calls `BinaryFormat::pack_archive(true, 0, 0, 0, 0, "", ...)` which sets `ARCHIVE_FLAG_EMPTY_FILE` (`0x02`) in a valid 48-byte archive.

3. **Raw Checksum & Line-Ending Parsing (`src/binary_format.cpp` & `src/input_handler.cpp`):**
   - `BinaryFormat::compute_crc32_str(raw_bytes)` -> `BinaryFormat::compute_crc32(...)` computes the IEEE 802.3 CRC32 (`0xEDB88320U` polynomial table) of the untouched input bytes.
   - `InputHandler::parse_bytes_to_entries(raw_bytes, entries)` scans bytes left-to-right and calls `DynamicArray<RawLogEntry>::push_back(...)` (`include/ds/dynamic_array.hpp`), tagging each line with a 2-bit `LineEnding` (`LE_CRLF`, `LE_LF`, `LE_CR`, or `LE_NONE` at EOF).

4. **Two-Tier Deduplication (`src/deduplicator.cpp` -> `PatternDeduplicator::deduplicate`):**
   - Instantiates two concrete `HashTable` maps (`include/ds/hash_table.hpp`): `exact_line_table` and `template_table`.
   - **For each `RawLogEntry` at index `i`:**
     - **Tier 1 (Exact Duplicate Check):** Calls `exact_line_table.try_get(raw.content, first_idx)` -> `HashTable::find` -> `fnv1a_64` (`64-bit FNV-1a`) -> walks `buckets_[idx].get_head()` (`LinkedList<HashEntry>::Node`) comparing **both** `hash` and full `key` string (`FR-05`).
       - *On Hit:* Appends `DedupRecord(true, first_idx, raw.ending)` to `out_stream.records`, increments `exact_dup_count` and the underlying template's frequency, and skips normalization (`0` parameters stored).
       - *On Miss:* Calls `exact_line_table.insert_or_assign(raw.content, i)` (which calls `HashTable::rehash` if load factor `> 0.75`).
     - **Tier 2 (Deterministic Variable Normalization — `src/preprocessor.cpp`):** Calls `Preprocessor::normalize_entry(raw, norm)`:
       - Escapes any literal `0x1F` byte as `0x1F 0x00` (`PARAM_ESC_LITERAL`).
       - At every non-word boundary (`!is_word_char`), tests candidate scanners in strict priority order:
         1. `match_timestamp` (`match_hms_time`, `match_hm_time`, `match_timezone_suffix`, `match_month_abbrev`) -> emits `0x1F 0x01` (`PARAM_TIME`)
         2. `match_uuid` (canonical 36-char `8-4-4-4-12` hex) -> emits `0x1F 0x02` (`PARAM_UUID`)
         3. `match_ipv4` (4 octets `0..255` + multi-dot lookbehind guard) -> emits `0x1F 0x03` (`PARAM_IP`)
         4. `match_hex` (`0x`/`0X` + hex digits) -> emits `0x1F 0x04` (`PARAM_HEX`)
         5. `match_number` (`can_start_negative_number`, integers/floats + multi-dot guard) -> emits `0x1F 0x05` (`PARAM_ID`)
       - Pushes matched substrings into `norm.params` (`DynamicArray<string>::push_back`).
     - **Template Dictionary Lookup:** Calls `template_table.try_get(norm.normalized_template, tpl_id)`.
       - *On Hit:* Increments `template_repeat_count` and `template_counts[tpl_id]`.
       - *On Miss:* Assigns new `tpl_id`, calls `template_table.insert_or_assign(...)`, and pushes template into `out_stream.templates`.
     - Appends `DedupRecord(false, tpl_id, raw.ending)` to `out_stream.records` and appends all `norm.params` into contiguous `out_stream.param_pool`.

5. **Compact Binary IR Serialization (`src/ir_serializer.cpp` -> `IRSerializer::serialize`):**
   - Writes 3-byte magic `"IR\x01"`.
   - Calls `IRSerializer::write_varint(...)` (unsigned LEB128) for `templates.size()`, `records.size()`, and `param_pool.size()`.
   - Calls `write_length_prefixed(...)` for every template string in `stream.templates`.
   - Packs each `DedupRecord` into a **1-byte control descriptor**:
     - `bit 7`: `is_exact_dup` (`1` = exact dup, `0` = template instance)
     - `bits 6..5`: 2-bit `LineEnding` (`0..3`)
     - `bit 4`: continuation flag (`1` if `ref_id >= 16`)
     - `bits 3..0`: `ref_id & 0x0F` (followed by `write_varint(ref_id >> 4)` only when `ref_id >= 16`)
   - Calls `write_length_prefixed(...)` for every parameter string in `stream.param_pool` (placing timestamps and IP prefixes side-by-side in memory).

6. **Trigram Hash-Chain LZ77 Compression (`src/lz77.cpp` -> `LZ77Engine::compress`):**
   - Allocates `DynamicArray<int64_t> head(32768, -1)` and `prev(32768, -1)`.
   - Processes `ir_bytes` in groups of **8 tokens**, reserving 1 flag byte per group:
     - Calls `find_best_match(ir_bytes, pos, head, prev, best_offset, best_len)`: hashes 3 bytes via `hash_trigram(...)` and walks `prev[cand & 32767]` up to `LZ77_MAX_CHAIN = 64` steps within `LZ77_WINDOW_SIZE = 32768` (`3..258` byte match).
     - **Match (`best_len >= 3`):** Sets flag bit to `1`, emits 3 bytes (`uint16_t(best_offset - 1)` little-endian + `uint8_t(best_len - 3)`), and inserts all covered trigrams via `insert_trigram(...)`.
     - **Literal:** Leaves flag bit `0`, emits 1 raw byte, and calls `insert_trigram(...)`.
   - Patches the group's flag byte every 8 tokens (capping worst-case incompressible expansion at `12.5%`).

7. **48-Byte `.ilcde` Container Packing & Disk Write (`src/binary_format.cpp` & `src/engine.cpp`):**
   - `BinaryFormat::pack_archive(...)` computes `payload_crc32 = compute_crc32_str(compressed_payload)`, checks invariants via `validate_header_invariants(...)`, and writes the 48-byte `"ILCD"` little-endian header (`write_u16_le`, `write_u64_le`, `write_u32_le`) followed by `compressed_payload`.
   - `InputHandler::write_raw_bytes(output_path, archive_bytes, out_error)` writes the `.ilcde` file in binary mode.
   - `populate_derived_metrics(*out_stats)` computes `CR`, `SS%`, `DR%`, and `MB/s` (`compute_throughput_mb_s`).

8. **Report & Top-N Ranked Templates (`src/cli_app.cpp` -> `src/deduplicator.cpp` -> `include/ds/merge_sort.hpp`):**
   - `stats.print_report()` prints compression statistics.
   - `PatternDeduplicator::print_top_templates(stream, top_n)` calls `get_sorted_template_stats(...)`, which converts internal sentinels to `{TIME}`, `{IP}`, `{UUID}`, `{HEX}`, `{ID}` via `Preprocessor::format_template_for_display(...)` and sorts `DynamicArray<TemplateRankItem>` via **`merge_sort(out_ranked)`** (`merge_sort_range` -> `merge_halves`, stable `O(T log T)`).

---

## Workflow 3 — Baseline Compression (`ilcde compress <in.log> <out.ilcde> --baseline`)

Used to isolate how much space deduplication saves compared to raw sliding-window LZ77 alone:

1. **`src/cli_app.cpp` -> `handle_compress()`** sets `baseline_mode = true` and calls `CompressionEngine::compress_file_baseline(...)` (`src/engine.cpp`).
2. **`CompressionEngine::compress_file_baseline()`:**
   - Calls `InputHandler::has_supported_extension(...)` and `InputHandler::read_raw_bytes(...)`.
   - Computes `original_crc` via `BinaryFormat::compute_crc32_str(raw_bytes)`.
   - Counts entries via `InputHandler::parse_bytes_to_entries(raw_bytes, entries)`.
   - **Skips `Preprocessor`, `PatternDeduplicator`, and `IRSerializer` completely.**
   - Passes `raw_bytes` directly into `LZ77Engine::compress(raw_bytes, compressed_payload)`.
   - Packs with `BinaryFormat::pack_archive(false, ...)` (`ARCHIVE_FLAG_INTELLIGENT` bit cleared) and writes via `InputHandler::write_raw_bytes(...)`.

---

## Workflow 4 — Dual-Gate Lossless Decompression (`ilcde decompress <in.ilcde> <out.log>`)

Decompression enforces **two independent integrity gates** so corrupted archives never write bad data to disk (`SRS NFR-07`, `TC-06`).

```mermaid
sequenceDiagram
    participant CLI as cli_app.cpp :: handle_decompress
    participant Eng as engine.cpp :: decompress_file
    participant Bin as binary_format.cpp :: unpack_archive
    participant LZ as lz77.cpp :: decompress
    participant IR as ir_serializer.cpp :: deserialize
    participant Ded as deduplicator.cpp :: expand_to_entries
    participant Pre as preprocessor.cpp :: reconstruct_line
    participant IO as input_handler.cpp

    CLI->>Eng: decompress_file(archive_path, output_path)
    Eng->>IO: read_raw_bytes(archive_path)
    Eng->>Bin: GATE 1: unpack_archive() (magic, version, bounds, payload_crc32)
    alt Intelligent Mode
        Eng->>LZ: decompress(payload, header.ir_size)
        Eng->>IR: deserialize(ir_bytes) -> DeduplicatedStream
        Eng->>Ded: expand_to_entries(stream)
        Ded->>Pre: reconstruct_line(template, param_pool, cursor)
        Eng->>IO: entries_to_bytes(entries) (restore LF/CRLF/CR/NONE)
    else Baseline Mode
        Eng->>LZ: decompress(payload, header.original_size)
    end
    Eng->>Bin: GATE 2: verify entry_count, original_size & compute_crc32_str == original_crc32
    Eng->>IO: write_raw_bytes(output_path, restored_bytes)
```

### Step-by-Step Function & File Trace

1. **Read Archive (`src/cli_app.cpp` -> `handle_decompress` -> `src/engine.cpp` -> `CompressionEngine::decompress_file`):**
   - Calls `InputHandler::read_raw_bytes(archive_path, archive_bytes, out_error)`.
2. **Integrity Gate 1 — Pre-Unpack (`src/binary_format.cpp` -> `BinaryFormat::unpack_archive`):**
   - Calls `BinaryFormat::parse_header_bytes(...)` (`read_u16_le`, `read_u64_le`, `read_u32_le`, and `validate_header_invariants` checking `"ILCD"` magic, version `1`, zero reserved bytes, and flag consistency).
   - Verifies `archive_bytes.size() == 48 + header.compressed_size`.
   - Computes `compute_crc32(...)` over the compressed payload and compares against `header.payload_crc32`. **Any mismatch aborts immediately before LZ77 runs.**
3. **Payload Decoding (`src/engine.cpp`):**
   - **If `header.is_empty_file()`:** Leaves `restored_bytes` empty (`0 B`).
   - **If Baseline Mode:** Calls `LZ77Engine::decompress(compressed_payload, header.original_size, restored_bytes, out_error)`.
   - **If Intelligent Mode:**
     1. `LZ77Engine::decompress(compressed_payload, header.ir_size, ir_bytes, out_error)` (`src/lz77.cpp`) expands flag-framed literals and 3-byte matches (copying byte-by-byte to support overlapping RLE `length > offset`, while rejecting invalid offsets or non-zero padding bits).
     2. `IRSerializer::deserialize(ir_bytes, stream, out_error)` (`src/ir_serializer.cpp`) checks `"IR\x01"`, decodes counts via `read_varint`, validates every template's sentinels via `validate_template_sentinels`, unpacks 1-byte record descriptors, checks exact expected parameter count, reads `param_pool` via `read_length_prefixed`, and ensures zero trailing bytes remain.
     3. `PatternDeduplicator::expand_to_entries(stream, entries, out_error)` (`src/deduplicator.cpp`) loops over `stream.records`:
        - `is_exact_dup == true`: Copies `out_entries[rec.ref_id].content` with `rec.ending`.
        - `is_exact_dup == false`: Calls `Preprocessor::reconstruct_line(stream.templates[rec.ref_id], stream.param_pool, param_cursor, ...)` (`src/preprocessor.cpp`), unescaping `0x1F 0x00 -> 0x1F` and substituting consecutive values from `param_pool` into `0x1F 0x01..0x05` slots.
     4. `InputHandler::entries_to_bytes(entries)` (`src/input_handler.cpp`) re-attaches the exact original terminator bytes via `line_ending_bytes(ending)` (`include/core/types.hpp`).
4. **Integrity Gate 2 — Pre-Write (`src/engine.cpp`):**
   - Verifies `entries.size() == header.entry_count` (Intelligent mode), `restored_bytes.size() == header.original_size`, and `BinaryFormat::compute_crc32_str(restored_bytes) == header.original_crc32`.
   - **Only after Gate 2 passes** does it call `InputHandler::write_raw_bytes(output_path, restored_bytes, out_error)` and print `DecompressionStats::print_report()`.

---

## Workflow 5 — `O(1)` Header Inspection (`ilcde stats`) & Byte Verification (`ilcde verify`)

### A. `ilcde stats <archive.ilcde>` (`O(1)` Constant Time)
1. `src/cli_app.cpp :: handle_stats` -> `src/engine.cpp :: CompressionEngine::inspect_archive`.
2. `src/binary_format.cpp :: BinaryFormat::read_header_only(file_path, out_header, out_error)`:
   - Opens `file_path` in binary mode, checks total file size via `seekg(0, ios::end)`, reads **only the first 48 bytes**, calls `parse_header_bytes(...)`, and confirms `file_size == 48 + out_header.compressed_size` without reading or decompressing the payload.
3. `include/core/binary_format.hpp :: ArchiveHeader::print_info()` prints all metadata fields; `handle_stats` prints `CR` and `SS%`.

### B. `ilcde verify <file_a> <file_b>`
1. `src/cli_app.cpp :: handle_verify` -> `src/engine.cpp :: CompressionEngine::verify_files_byte_equal`.
2. Calls `InputHandler::read_raw_bytes` on both paths and evaluates `bytes_a.size() == bytes_b.size() && bytes_a == bytes_b`, returning exit code `0` (`[MATCH]`) or `1` (`[MISMATCH]`).

---

## Workflow 6 — Baseline vs. Intelligent Benchmark Comparator (`ilcde compare <input.log>`)

1. `src/cli_app.cpp :: handle_compare` -> `src/benchmark.cpp :: BenchmarkRunner::compare_file(input_path, result, err)`.
2. **Baseline Round-Trip:**
   - `CompressionEngine::compress_file_baseline(input_path, "tmp_ilcde_cmp_base.ilcde", ...)`
   - `CompressionEngine::decompress_file("tmp_ilcde_cmp_base.ilcde", "tmp_ilcde_cmp_base.restored.log", ...)`
   - `CompressionEngine::verify_files_byte_equal(input_path, "tmp_ilcde_cmp_base.restored.log", ...)`
3. **Intelligent Round-Trip:**
   - `CompressionEngine::compress_file_intelligent(input_path, "tmp_ilcde_cmp_intel.ilcde", ...)`
   - `CompressionEngine::decompress_file("tmp_ilcde_cmp_intel.ilcde", "tmp_ilcde_cmp_intel.restored.log", ...)`
   - `CompressionEngine::verify_files_byte_equal(input_path, "tmp_ilcde_cmp_intel.restored.log", ...)`
4. **Cleanup & Table Output:**
   - `cleanup_temp_files(...)` (`std::remove`) unconditionally deletes all 4 temp files on both success and failure.
   - `ComparisonResult::print_comparison_table()` prints the side-by-side table and byte-savings delta (or honest metadata overhead summary per SRS Section 9.4).

---

## Workflow 7 — Interactive Menu-Driven Console UI & Live DSA Explorer (`ilcde` / `ilcde menu`)

Implemented in `src/console_menu.cpp` using `getline()` exclusively so invalid text or EOF never causes an infinite `cin >> int` failure loop.

### A. Input Validation Loop (`ConsoleMenu::run_interactive`)
- `read_validated_int(in, out, prompt, min_val, max_val, out_val)` reads a full line via `getline()`, trims whitespace via `trim_whitespace()`, and validates bounds/digits via `parse_int_in_range()`.
- Main menu choices `1..5` call `handle_menu_compress`, `handle_menu_decompress`, `handle_menu_stats`, `handle_menu_compare`, and `handle_menu_verify` (which delegate directly to Workflows 2–6).
- Choice `7` calls `ConsoleMenu::print_ds_justifications_and_complexity(out)`.

### B. Option `6` — Live DSA Operations Explorer (`run_dsa_explorer`)
Maintains a live `HashTable dict_table`, `DynamicArray<ExplorerTemplateSlot> slots`, and `Stack<string> action_history`:

| Sub-Option | Operation | Exact Functions Called |
|---|---|---|
| **`1`** | **Insert Log Line** | `read_non_empty_trimmed` -> `explorer_insert_line`: `Preprocessor::normalize_entry` -> `hash_string_fnv1a` (`include/ds/hash_table.hpp`) -> `dict_table.try_get` (increments `slots[id].frequency` on hit) or `Preprocessor::format_template_for_display` + `dict_table.insert_or_assign` + `slots.push_back` -> `action_history.push(...)` (`include/ds/stack.hpp`). |
| **`2`** | **Search by Log Line** | `read_raw_log_line` (`strip_trailing_cr`) -> `Preprocessor::normalize_entry` -> `hash_string_fnv1a` -> `dict_table.try_get(norm.normalized_template, found_id)`. |
| **`3`** | **Update Frequency** | `count_active_slots` -> `read_validated_int` -> updates `slots[tid].frequency = new_freq` -> `action_history.push(...)`. |
| **`4`** | **Delete Template** | `dict_table.erase(slots[tid].normalized_key)` (`include/ds/hash_table.hpp`), which walks `buckets_[idx].get_head()` and calls **`LinkedList<HashEntry>::remove_at(pos)`** (`include/ds/linked_list.hpp`) to unlink & `delete` the node -> marks `slots[tid].active = false` -> `action_history.push(...)`. |
| **`5`** | **Traverse & Rank** | Collects active slots into `DynamicArray<TemplateRankItem> ranked` -> calls **`merge_sort(ranked)`** (`include/ds/merge_sort.hpp`) -> copies `Stack<string> copy_stack = action_history` and pops top 5 recent operations via **`Stack::pop_value()`**. |
| **`6`** | **FIFO Queue File Load** | `InputHandler::read_log_file` -> **`InputHandler::enqueue_entries(entries, entry_queue)`** (`Queue<RawLogEntry>::enqueue` in `include/ds/queue.hpp`) -> drains FIFO order via **`entry_queue.dequeue()`** into `explorer_insert_line`. |
| **`7`** | **HashTable Stats** | Queries `dict_table.size()`, `dict_table.bucket_count()`, and `dict_table.non_empty_bucket_count()` to compute live load factor. |

---

## Workflow 8 — Interactive Web Visualizer (`web/index.html` + `web/app.js`)

The browser UI runs a **bit-for-bit binary-compatible JavaScript port** of the C++ engine inside `web/app.js` (`initBrowserApp()`), wired via `bindClick(id, handler)` and live feedback via `showActionToast(message, tone)`.

### A. Button -> JS Function -> C++ Equivalent Mapping

| Web UI Tab / Button (`web/index.html`) | JS Handler & Pipeline (`web/app.js`) | Exact C++ Counterpart |
|---|---|---|
| **Tab Bar** (`#tab-studio`, `#tab-inspector`, `#tab-dsa`, `#tab-benchmarks`) | `selectTab(targetTab)` -> toggles `aria-selected`, `panel.hidden`, and `.is-hidden` | `ConsoleMenu::run_interactive` menu navigation |
| **`SRS 4-Line Example`** (`#btn-load-srs`) | Loads `SRS_EXAMPLE_TEXT` -> `runFullPipeline(utf8Encode(...))` | `ilcde compress datasets/00_srs_example.log ...` |
| **`Generate & Compress`** (`#btn-generate-logs`) | `generateSyntheticLogs(profile, lines)` (`makePrng` LCG) -> `runFullPipeline(...)` | Synthetic generator (`tc08_large_repetitive_dataset_stress` in `tests/test_system.cpp`) |
| **`Upload .log / .txt`** (`#btn-upload-log` -> `#file-upload-log`) | `FileReader.readAsArrayBuffer` -> `runFullPipeline(new Uint8Array(result))` (preserves raw `CRLF`) | `InputHandler::read_raw_bytes` + `CompressionEngine` |
| **`Run ILCDE Compression Pipeline`** (`#btn-compress-now`) | `runFullPipeline` -> `compressRawBytesIntelligent` + `compressRawBytesBaseline` + `renderKpisAndStudio` | `CompressionEngine::compress_file_intelligent` + `compress_file_baseline` |
| **`Download .ilcde Archive`** (`#btn-download-ilcde`) | `triggerDownload(state.cleanArchiveBytes, "compressed_output.ilcde")` | `InputHandler::write_raw_bytes` (`.ilcde` unpacks directly in `bin/ilcde.exe`) |
| **`Decompress & Verify Now`** (`#btn-decompress-active`) | `runInspectorDecompression` -> `decompressArchiveBytes` + `sha256HexSync` + `renderHeaderAndHex` | `CompressionEngine::decompress_file` + `verify_files_byte_equal` |
| **`Simulate 1-Byte Tamper (TC-06)`** (`#btn-simulate-corrupt`) | Flips `copy[48] ^= 0xFF` -> `runInspectorDecompression` -> Gate 1 throws payload CRC32 error | `tc06_corrupted_archive_rejection` (`tests/test_system.cpp`) |
| **`Reset Clean Archive`** (`#btn-restore-clean`) | Restores `state.cleanArchiveBytes` -> `runInspectorDecompression` (`PASS`) | Clean `.ilcde` round-trip |
| **`Open .ilcde File`** (`#btn-upload-ilcde` -> `#file-upload-ilcde`) | `FileReader.readAsArrayBuffer` -> `decompressArchiveBytes` (can unpack archives created by `bin/ilcde.exe`) | `CompressionEngine::decompress_file` |
| **Tab 3 DSA CRUD** (`#btn-dsa-insert`, `#btn-dsa-search`, `#btn-dsa-update`, `#btn-dsa-delete`, `#btn-dsa-load-queue`, `#btn-dsa-reset`) | `dsaInsertLine`, `HashTable.tryGet` / `insertOrAssign` / `erase` (`LinkedList.removeWhere`), `Queue.enqueue`/`dequeue`, `mergeSort`, `Stack.push`/`toArrayTopFirst`, `renderDsaExplorer` | `run_dsa_explorer` (`src/console_menu.cpp`) |
| **`Re-Verify Live 4-Profile Benchmark`** (`#btn-run-browser-bench`) & **`Load in Studio`** (`.bench-load-btn`) | Runs 4 synthetic profiles (`5,200` lines total) through compress + decompress + `sha256HexSync` -> `renderBenchmarkTable` | `BenchmarkRunner::compare_file` + `tc10_baseline_vs_intelligent_4_datasets` |

### B. Internal JS Engine Call Chain (`runFullPipeline` in `web/app.js`)
1. `parseBytesToEntries(rawU8)` -> splits raw bytes while tagging `LE_NONE` / `LE_LF` / `LE_CRLF` / `LE_CR`.
2. Enqueues and drains entries through custom ring-buffer `Queue` (`enqueue` -> `dequeue`).
3. `deduplicateEntries(queuedEntries)` -> uses two `HashTable` instances (`fnv1a64BinaryString` using 64-bit `BigInt` + `LinkedList` buckets) and `normalizeEntry` (`matchTimestamp`, `matchUuid`, `matchIpv4`, `matchHex`, `matchNumber` emitting `0x1F` sentinels).
4. `serializeIR(stream)` -> emits `"IR\x01"`, `writeVarint` (LEB128), `writeLengthPrefixed`, and 1-byte record control headers.
5. `lz77Compress(irBytes)` -> 32 KB sliding window with `hashTrigram`, `insertTrigram`, `Int32Array` `head[]`/`prev[]` chains (`max 64`), and 8-item flag bitmasks.
6. `packArchive(...)` -> computes `computeCrc32` (`CRC32_TABLE` `0xEDB88320`) and writes the 48-byte little-endian `"ILCD"` header via `DataView` (`writeU64LE`).
7. `getRankedTemplates(stream)` -> ranks templates via custom stable `mergeSort` and renders color-coded placeholder pills via `renderHighlightedTemplateHtml`.

---

## Workflow 9 — Build, Automated 4-Act Demo & Test Suites

1. **Build Workflow (`scripts/build.ps1`, `scripts/build.sh`, `Makefile`):**
   - Compiles all `src/*.cpp` files with `g++ -std=c++17 -O3 -Wall -Wextra -Werror -Iinclude` into `bin/ilcde(.exe)` and links library sources (excluding `src/main.cpp`) with each test harness to produce `bin/ilcde_tests`, `bin/test_phase2`, `bin/test_phase3`, and `bin/test_system`.
2. **Automated 4-Act Demo (`scripts/demo.ps1`, `scripts/demo.sh`):**
   - **Act 1:** Runs `ilcde compress` + `ilcde stats` on `datasets/00_srs_example.log`.
   - **Act 2:** Runs `ilcde compress` -> `ilcde decompress` -> `ilcde verify` + OS `SHA-256` hash comparison on `datasets/04_mixed_realistic.log`.
   - **Act 3A & 3B:** Pipes an 18-step CRUD script into `ilcde menu` (Option `6`), then runs `ilcde compare` across `datasets/01..04_*.log`.
   - **Act 4:** Executes all 4 test binaries (`48,119 / 48,119` assertions) and cleans up `bin/demo_*` in `finally` / `trap EXIT`.
3. **Automated Test Harnesses (`tests/`):**
   - `tests/test_ds.cpp`: Exercises `DynamicArray`, `LinkedList`, `HashTable` (including forced hash collisions), `Queue` wrap-around, `Stack`, and `merge_sort` stability (`47,530` assertions).
   - `tests/test_phase2.cpp`: Exercises `InputHandler`, `Preprocessor` variable types & `0x1F` escaping, `PatternDeduplicator`, and `IRSerializer` corruption checks (`276` assertions).
   - `tests/test_phase3.cpp`: Exercises `LZ77Engine` (`TC-04` incompressible bound, multi-window wrap-around), `BinaryFormat` CRC32 vectors & `TC-06` tamper rejection, and `CompressionEngine` Gates 1 & 2 (`176` assertions).
   - `tests/test_system.cpp`: Exercises `TC-01..TC-10` + CLI + `ConsoleMenu` grouped into **Normal**, **Boundary**, and **Invalid-Input** scenarios (`137` assertions, including `tc08_large_repetitive_dataset_stress` generating & round-tripping `40,000` lines / `2.24 MB` -> `2,664 B` at `839.34x`).
