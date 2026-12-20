/*
 * File: src/console_menu.cpp
 * Purpose:
 *   Implements ConsoleMenu providing a validated, menu-driven C++ console UI
 *   and an interactive DSA Operations Explorer demonstrating Insertion,
 *   Searching, Updating, Deletion, Traversal, FIFO Queue loading, LIFO
 *   Stack history, and MergeSort ranking on custom Phase 1 structures
 *   (SRS FR-12..14, NFR-03 + Course Project Expectations #2, #3, #4, #5).
 *
 * Key Idea:
 *   Uses getline() exclusively for every prompt — never raw (in >> int) —
 *   so empty lines, alphabetic text, negative/overflow integers, and EOF
 *   are handled safely with clear feedback and zero crash risk.
 *
 * Complexity Summary:
 *   - Insert / Search / Delete in Explorer: O(1) average via HashTable
 *   - Traverse & Rank in Explorer:          O(T log T) via merge_sort
 *   - File Load into Explorer:              O(N) via InputHandler + Queue
 */

#include "cli/console_menu.hpp"

#include <iomanip>
#include <iostream>
#include <string>

#include "cli/benchmark.hpp"
#include "core/binary_format.hpp"
#include "core/deduplicator.hpp"
#include "core/engine.hpp"
#include "core/input_handler.hpp"
#include "core/preprocessor.hpp"
#include "core/types.hpp"
#include "ds/dynamic_array.hpp"
#include "ds/hash_table.hpp"
#include "ds/merge_sort.hpp"
#include "ds/queue.hpp"
#include "ds/stack.hpp"

using namespace std;
using namespace ilcde;

/*
 * Struct: ExplorerTemplateSlot
 *   Stores one template record managed interactively inside the live
 *   DSA Operations Explorer submenu (Option 6).
 */
struct ExplorerTemplateSlot {
    int id;
    string normalized_key;
    string display_text;
    int frequency;
    uint64_t hash_fingerprint;
    bool active;

    ExplorerTemplateSlot()
        : id(0),
          normalized_key(""),
          display_text(""),
          frequency(0),
          hash_fingerprint(0),
          active(false) {}

    ExplorerTemplateSlot(int slot_id,
                         const string& norm_key,
                         const string& display,
                         int freq,
                         uint64_t hash_val)
        : id(slot_id),
          normalized_key(norm_key),
          display_text(display),
          frequency(freq),
          hash_fingerprint(hash_val),
          active(true) {}
};

/* -------------------- Input Validation Helpers -------------------- */

/*
 * Helper: trim_whitespace
 *   Removes leading and trailing ASCII whitespace characters (' ', '\t',
 *   '\r', '\n') from text so accidental spaces do not break validation.
 */
static string trim_whitespace(const string& text) {
    size_t start = 0;
    while (start < text.size() &&
           (text[start] == ' ' || text[start] == '\t' ||
            text[start] == '\r' || text[start] == '\n')) {
        ++start;
    }

    size_t end = text.size();
    while (end > start &&
           (text[end - 1] == ' ' || text[end - 1] == '\t' ||
            text[end - 1] == '\r' || text[end - 1] == '\n')) {
        --end;
    }

    return text.substr(start, end - start);
}

/*
 * Helper: strip_trailing_cr
 *   Removes a trailing '\r' (from Windows CRLF piped input) while keeping
 *   meaningful internal spaces in log message lines intact.
 */
static string strip_trailing_cr(const string& text) {
    if (!text.empty() && text[text.size() - 1] == '\r') {
        return text.substr(0, text.size() - 1);
    }
    return text;
}

/*
 * Helper: parse_int_in_range
 *   Strictly parses a signed integer from trimmed text and checks bounds
 *   [min_val, max_val]. Rejects empty strings, trailing junk, and overflow.
 */
static bool parse_int_in_range(const string& raw_text,
                               int min_val,
                               int max_val,
                               int& out_val) {
    string s = trim_whitespace(raw_text);
    if (s.empty()) {
        return false;
    }

    size_t idx = 0;
    bool negative = false;
    if (s[0] == '-') {
        negative = true;
        idx = 1;
    } else if (s[0] == '+') {
        idx = 1;
    }

    if (idx >= s.size()) {
        return false;
    }

    long long acc = 0;
    const long long limit = 1000000000LL;
    for (; idx < s.size(); ++idx) {
        char ch = s[idx];
        if (ch < '0' || ch > '9') {
            return false;
        }
        acc = acc * 10 + (long long)(ch - '0');
        if (acc > limit) {
            return false;
        }
    }

    if (negative) {
        acc = -acc;
    }
    if (acc < (long long)min_val || acc > (long long)max_val) {
        return false;
    }

    out_val = (int)acc;
    return true;
}

/*
 * Helper: read_validated_int
 *   Prompts until the user enters a valid integer in [min_val, max_val].
 *   Returns false cleanly on EOF so automated/piped sessions never hang.
 */
static bool read_validated_int(istream& in,
                               ostream& out,
                               const string& prompt,
                               int min_val,
                               int max_val,
                               int& out_val) {
    string line;
    while (true) {
        out << prompt;
        out.flush();
        if (!getline(in, line)) {
            out << "\n[EOF reached — exiting menu cleanly.]\n";
            return false;
        }
        if (parse_int_in_range(line, min_val, max_val, out_val)) {
            return true;
        }
        out << "  [Invalid input] Please enter an integer between "
            << min_val << " and " << max_val << ".\n";
    }
}

/*
 * Helper: read_non_empty_trimmed
 *   Prompts until non-empty trimmed text is entered (used for file paths).
 *   Returns false cleanly on EOF.
 */
static bool read_non_empty_trimmed(istream& in,
                                   ostream& out,
                                   const string& prompt,
                                   string& out_text) {
    string line;
    while (true) {
        out << prompt;
        out.flush();
        if (!getline(in, line)) {
            out << "\n[EOF reached — exiting menu cleanly.]\n";
            return false;
        }
        string cleaned = trim_whitespace(line);
        if (!cleaned.empty()) {
            out_text = cleaned;
            return true;
        }
        out << "  [Invalid input] Value cannot be empty. Please try again.\n";
    }
}

/*
 * Helper: read_raw_log_line
 *   Reads one literal log line for the DSA Explorer (keeps internal spacing
 *   while rejecting completely empty lines). Returns false cleanly on EOF.
 */
static bool read_raw_log_line(istream& in,
                              ostream& out,
                              const string& prompt,
                              string& out_line) {
    string line;
    while (true) {
        out << prompt;
        out.flush();
        if (!getline(in, line)) {
            out << "\n[EOF reached — exiting menu cleanly.]\n";
            return false;
        }
        string cleaned = strip_trailing_cr(line);
        if (!trim_whitespace(cleaned).empty()) {
            out_line = cleaned;
            return true;
        }
        out << "  [Invalid input] Log line cannot be empty.\n";
    }
}

/* -------------------- DSA Explorer Helpers -------------------- */

/*
 * Helper: explorer_insert_line
 *   Normalizes a raw log line, checks HashTable in O(1) average time,
 *   and either increments the existing template count or inserts a new entry.
 *   Returns true if a brand-new template was added, false if incremented.
 */
static bool explorer_insert_line(const string& raw_line,
                                 HashTable& dict_table,
                                 DynamicArray<ExplorerTemplateSlot>& slots,
                                 int& out_template_id,
                                 NormalizedEntry& out_norm,
                                 uint64_t& out_hash) {
    RawLogEntry raw(raw_line, LE_LF);
    Preprocessor::normalize_entry(raw, out_norm);
    out_hash = hash_string_fnv1a(out_norm.normalized_template);

    int existing_id = -1;
    if (dict_table.try_get(out_norm.normalized_template, existing_id)) {
        slots[(size_t)existing_id].frequency += 1;
        out_template_id = existing_id;
        return false;
    }

    int new_id = (int)slots.size();
    string display = Preprocessor::format_template_for_display(out_norm.normalized_template);
    dict_table.insert_or_assign(out_norm.normalized_template, new_id);
    slots.push_back(ExplorerTemplateSlot(new_id,
                                         out_norm.normalized_template,
                                         display,
                                         1,
                                         out_hash));
    out_template_id = new_id;
    return true;
}

/*
 * Helper: count_active_slots
 *   Counts how many template slots are currently active (not deleted).
 */
static size_t count_active_slots(const DynamicArray<ExplorerTemplateSlot>& slots) {
    size_t count = 0;
    for (size_t i = 0; i < slots.size(); ++i) {
        if (slots[i].active) {
            ++count;
        }
    }
    return count;
}

/*
 * Helper: run_dsa_explorer
 *   Interactive submenu demonstrating all core DSA operations required by
 *   the course rubric: Insert, Search, Update, Delete, Traverse & Rank
 *   (MergeSort), Queue-based file loading, Stack history, and HashTable stats.
 */
static void run_dsa_explorer(istream& in, ostream& out) {
    HashTable dict_table;
    DynamicArray<ExplorerTemplateSlot> slots;
    Stack<string> action_history;

    while (true) {
        out << "\n------------------------------------------------------------\n"
            << " DSA Operations Explorer (HashTable + LinkedList + MergeSort)\n"
            << " Active Templates: " << dict_table.size()
            << " | History Entries (Stack): " << action_history.size() << "\n"
            << "------------------------------------------------------------\n"
            << "  1. Insert log line / template (normalize & insert)\n"
            << "  2. Search template by log line (O(1) avg HashTable lookup)\n"
            << "  3. Update template frequency count by ID\n"
            << "  4. Delete template by ID (LinkedList chain removal)\n"
            << "  5. Traverse all templates & rank (MergeSort) + Stack log\n"
            << "  6. Load templates from a .log/.txt file (via FIFO Queue)\n"
            << "  7. View HashTable bucket & load-factor stats\n"
            << "  0. Back to Main Menu\n"
            << "------------------------------------------------------------\n";

        int choice = 0;
        if (!read_validated_int(in, out, "Enter DSA option (0-7): ", 0, 7, choice)) {
            return;
        }

        if (choice == 0) {
            return;
        } else if (choice == 1) {
            string line;
            if (!read_non_empty_trimmed(in, out, "Enter sample log line: ", line)) {
                return;
            }
            int tid = -1;
            NormalizedEntry norm;
            uint64_t h = 0;
            bool is_new = explorer_insert_line(line, dict_table, slots, tid, norm, h);
            ExplorerTemplateSlot& slot = slots[(size_t)tid];

            out << (is_new ? "  [INSERTED] " : "  [UPDATED] ")
                << "Template ID = T" << tid
                << ", Count = " << slot.frequency
                << ", FNV-1a = 0x" << hex << h << dec << "\n"
                << "  Normalized: " << slot.display_text << "\n"
                << "  Extracted Params (" << norm.params.size() << "): ";
            if (norm.params.empty()) {
                out << "(none)\n";
            } else {
                for (size_t i = 0; i < norm.params.size(); ++i) {
                    out << "[" << norm.params[i] << "]";
                    if (i + 1 < norm.params.size()) {
                        out << ", ";
                    }
                }
                out << "\n";
            }
            action_history.push((is_new ? "INSERT T" : "INCREMENT T") + to_string(tid));
        } else if (choice == 2) {
            string line;
            if (!read_raw_log_line(in, out, "Enter log line to search: ", line)) {
                return;
            }
            RawLogEntry raw(line, LE_LF);
            NormalizedEntry norm;
            Preprocessor::normalize_entry(raw, norm);
            uint64_t h = hash_string_fnv1a(norm.normalized_template);
            string display = Preprocessor::format_template_for_display(norm.normalized_template);

            int found_id = -1;
            if (dict_table.try_get(norm.normalized_template, found_id)) {
                const ExplorerTemplateSlot& slot = slots[(size_t)found_id];
                out << "  [FOUND] Template ID = T" << found_id
                    << ", Frequency = " << slot.frequency
                    << ", FNV-1a = 0x" << hex << h << dec << "\n"
                    << "  Template: " << slot.display_text << "\n";
            } else {
                out << "  [Not Found] No active template matches '" << display
                    << "' (FNV-1a = 0x" << hex << h << dec << ").\n";
            }
        } else if (choice == 3) {
            if (slots.empty() || count_active_slots(slots) == 0) {
                out << "  [Info] Dictionary is empty. Insert or load templates first.\n";
                continue;
            }
            int tid = 0;
            if (!read_validated_int(in,
                                    out,
                                    "Enter Template ID to update (0-" + to_string(slots.size() - 1) + "): ",
                                    0,
                                    (int)slots.size() - 1,
                                    tid)) {
                return;
            }
            if (!slots[(size_t)tid].active) {
                out << "  [Not Found] Template T" << tid << " was deleted and is inactive.\n";
                continue;
            }
            int new_freq = 1;
            if (!read_validated_int(in,
                                    out,
                                    "Enter new frequency count (1-1000000): ",
                                    1,
                                    1000000,
                                    new_freq)) {
                return;
            }
            int old_freq = slots[(size_t)tid].frequency;
            slots[(size_t)tid].frequency = new_freq;
            out << "  [UPDATED] T" << tid << " frequency changed: "
                << old_freq << " -> " << new_freq << "\n";
            action_history.push("UPDATE T" + to_string(tid) + " (" +
                                to_string(old_freq) + "->" + to_string(new_freq) + ")");
        } else if (choice == 4) {
            if (slots.empty() || count_active_slots(slots) == 0) {
                out << "  [Info] Dictionary is empty. Nothing to delete.\n";
                continue;
            }
            int tid = 0;
            if (!read_validated_int(in,
                                    out,
                                    "Enter Template ID to delete (0-" + to_string(slots.size() - 1) + "): ",
                                    0,
                                    (int)slots.size() - 1,
                                    tid)) {
                return;
            }
            if (!slots[(size_t)tid].active) {
                out << "  [Not Found] Template T" << tid << " is already deleted.\n";
                continue;
            }
            bool removed = dict_table.erase(slots[(size_t)tid].normalized_key);
            slots[(size_t)tid].active = false;
            if (removed) {
                out << "  [DELETED] Template T" << tid
                    << " removed from HashTable LinkedList chain.\n";
                action_history.push("DELETE T" + to_string(tid));
            } else {
                out << "  [Warning] Slot T" << tid << " was not found in HashTable.\n";
            }
        } else if (choice == 5) {
            DynamicArray<TemplateRankItem> ranked;
            for (size_t i = 0; i < slots.size(); ++i) {
                if (slots[i].active) {
                    ranked.push_back(TemplateRankItem(slots[i].id,
                                                      slots[i].frequency,
                                                      slots[i].display_text));
                }
            }
            if (ranked.empty()) {
                out << "  [Info] No active templates to traverse.\n";
            } else {
                merge_sort(ranked);
                out << "  Active Templates Ranked via MergeSort (" << ranked.size() << " total):\n";
                for (size_t i = 0; i < ranked.size(); ++i) {
                    out << "    " << (i + 1) << ". T" << ranked[i].template_id
                        << " [" << ranked[i].count << "x] "
                        << ranked[i].display_template << "\n";
                }
            }

            /* Also demonstrate LIFO Stack traversal of recent actions (non-destructive copy). */
            if (!action_history.empty()) {
                Stack<string> copy_stack = action_history;
                size_t show = (copy_stack.size() < 5) ? copy_stack.size() : 5;
                out << "  Recent Operations (LIFO Stack, latest " << show << "):\n";
                for (size_t i = 0; i < show; ++i) {
                    out << "    - " << copy_stack.pop_value() << "\n";
                }
            }
        } else if (choice == 6) {
            string path;
            if (!read_non_empty_trimmed(in, out, "Enter .log/.txt file path to load: ", path)) {
                return;
            }
            DynamicArray<RawLogEntry> entries;
            size_t file_size = 0;
            string err;
            if (!InputHandler::read_log_file(path, entries, file_size, err)) {
                out << "  [Error] " << err << "\n";
                continue;
            }

            Queue<RawLogEntry> entry_queue;
            InputHandler::enqueue_entries(entries, entry_queue);

            size_t new_templates = 0;
            size_t repeats = 0;
            while (!entry_queue.empty()) {
                RawLogEntry item = entry_queue.dequeue();
                int tid = -1;
                NormalizedEntry norm;
                uint64_t h = 0;
                bool is_new = explorer_insert_line(item.content, dict_table, slots, tid, norm, h);
                if (is_new) {
                    ++new_templates;
                } else {
                    ++repeats;
                }
            }

            out << "  [LOADED] " << entries.size() << " lines (" << file_size
                << " B) via FIFO Queue -> " << new_templates
                << " new templates, " << repeats << " template repeats.\n";
            action_history.push("LOAD " + to_string(entries.size()) + " lines");
        } else if (choice == 7) {
            double load_factor = 0.0;
            if (dict_table.bucket_count() > 0) {
                load_factor = (double)dict_table.size() / (double)dict_table.bucket_count();
            }
            out << "  HashTable Stats {\n"
                << "    active_entries: " << dict_table.size() << "\n"
                << "    bucket_count:   " << dict_table.bucket_count() << "\n"
                << "    used_buckets:   " << dict_table.non_empty_bucket_count() << "\n"
                << "    load_factor:    " << fixed << setprecision(4) << load_factor << "\n"
                << "    deleted_slots:  " << (slots.size() - count_active_slots(slots)) << "\n"
                << "  }\n";
        }
    }
}

/* -------------------- Main Menu Action Handlers -------------------- */

static bool handle_menu_compress(istream& in, ostream& out) {
    string input_path;
    string output_path;
    if (!read_non_empty_trimmed(in, out, "Enter input log path (.log/.txt): ", input_path)) {
        return false;
    }
    if (!read_non_empty_trimmed(in, out, "Enter output archive path (.ilcde): ", output_path)) {
        return false;
    }
    int mode = 1;
    if (!read_validated_int(in,
                            out,
                            "Select mode (1 = Intelligent [Dedup+IR+LZ77], 2 = Baseline [Raw LZ77]): ",
                            1,
                            2,
                            mode)) {
        return false;
    }

    CompressionStats stats;
    string err;
    if (mode == 2) {
        if (!CompressionEngine::compress_file_baseline(input_path, output_path, &stats, err)) {
            out << "  [Error] " << err << "\n";
            return true;
        }
        out << "Compressed (Baseline) -> " << output_path << "\n";
        stats.print_report();
    } else {
        int top_n = 5;
        if (!read_validated_int(in, out, "How many top templates to show (0-50): ", 0, 50, top_n)) {
            return false;
        }
        DeduplicatedStream stream;
        if (!CompressionEngine::compress_file_intelligent(input_path, output_path, &stats, err, &stream)) {
            out << "  [Error] " << err << "\n";
            return true;
        }
        out << "Compressed (Intelligent) -> " << output_path << "\n";
        stats.print_report();
        if (top_n > 0 && !stream.templates.empty()) {
            out << "\n";
            PatternDeduplicator::print_top_templates(stream, (size_t)top_n);
        }
    }
    return true;
}

static bool handle_menu_decompress(istream& in, ostream& out) {
    string archive_path;
    string output_path;
    if (!read_non_empty_trimmed(in, out, "Enter input .ilcde archive path: ", archive_path)) {
        return false;
    }
    if (!read_non_empty_trimmed(in, out, "Enter output restored log path: ", output_path)) {
        return false;
    }

    DecompressionStats stats;
    string err;
    if (!CompressionEngine::decompress_file(archive_path, output_path, &stats, err)) {
        out << "  [Error] " << err << "\n";
        return true;
    }
    out << "Decompressed -> " << output_path << "\n";
    stats.print_report();
    return true;
}

static bool handle_menu_stats(istream& in, ostream& out) {
    string archive_path;
    if (!read_non_empty_trimmed(in, out, "Enter .ilcde archive path to inspect: ", archive_path)) {
        return false;
    }

    ArchiveHeader header;
    string err;
    if (!CompressionEngine::inspect_archive(archive_path, header, err)) {
        out << "  [Error] " << err << "\n";
        return true;
    }
    header.print_info();
    if (!header.is_empty_file() && header.original_size > 0) {
        uint64_t total_archive = (uint64_t)ARCHIVE_HEADER_SIZE + header.compressed_size;
        double cr = (double)header.original_size / (double)total_archive;
        double ss = 100.0 * ((double)header.original_size - (double)total_archive) /
                    (double)header.original_size;
        out << fixed << setprecision(2)
            << "  Compression ratio: " << cr << "x\n"
            << "  Space saved:       " << ss << " %\n";
    }
    return true;
}

static bool handle_menu_compare(istream& in, ostream& out) {
    string input_path;
    if (!read_non_empty_trimmed(in, out, "Enter .log/.txt path to compare: ", input_path)) {
        return false;
    }

    ComparisonResult result;
    string err;
    if (!BenchmarkRunner::compare_file(input_path, result, err)) {
        out << "  [Error] " << err << "\n";
        return true;
    }
    result.print_comparison_table();
    return true;
}

static bool handle_menu_verify(istream& in, ostream& out) {
    string path_a;
    string path_b;
    if (!read_non_empty_trimmed(in, out, "Enter first file path: ", path_a)) {
        return false;
    }
    if (!read_non_empty_trimmed(in, out, "Enter second file path: ", path_b)) {
        return false;
    }

    bool equal = false;
    string err;
    if (!CompressionEngine::verify_files_byte_equal(path_a, path_b, equal, err)) {
        out << "  [Error] " << err << "\n";
        return true;
    }
    out << (equal ? "[MATCH] Files are 100% byte-for-byte identical.\n"
                  : "[MISMATCH] Files differ.\n");
    return true;
}

/* -------------------- Public ConsoleMenu Methods -------------------- */

/*
 * Method: ConsoleMenu::print_ds_justifications_and_complexity
 *   Displays why each custom data structure and algorithm was selected and
 *   lists exact time and space complexities (Course Expectations #2 & #5).
 */
void ConsoleMenu::print_ds_justifications_and_complexity(ostream& out) {
    out << "\n=======================================================================\n"
        << " ILCDE Data Structure Justifications & Time/Space Complexity Analysis\n"
        << "=======================================================================\n"
        << "1. DynamicArray<T>\n"
        << "   Why: Contiguous heap storage for tokens, templates, parameters, and\n"
        << "        LZ77 hash tables with fast cache-friendly random access.\n"
        << "   Complexity: Index O(1) | push_back O(1) amort. | Space O(n)\n\n"
        << "2. LinkedList<T>\n"
        << "   Why: Dynamic separate-chaining buckets inside HashTable; avoids\n"
        << "        expensive shifts when resolving collisions or deleting entries.\n"
        << "   Complexity: Insert O(1) | Search/Delete O(k) chain | Space O(n)\n\n"
        << "3. HashTable (Non-Template: string -> int, 64-bit FNV-1a)\n"
        << "   Why: Instant duplicate-line & template lookup with full key compare\n"
        << "        so collisions never cause false matches (SRS FR-05..FR-07).\n"
        << "   Complexity: Insert/Find/Erase O(1) avg, O(n) worst | Rehash O(n)\n\n"
        << "4. Queue<T> (Circular Ring Buffer)\n"
        << "   Why: Preserves strict FIFO ordering when feeding log lines from\n"
        << "        InputHandler into Preprocessor (SRS FR-02, Section 6.1.E).\n"
        << "   Complexity: Enqueue O(1) amort. | Dequeue O(1) | Space O(n)\n\n"
        << "5. Stack<T> (Array-Backed LIFO)\n"
        << "   Why: Tracks LIFO operation history inside the DSA Explorer and\n"
        << "        supports reversal/parsing helpers (SRS Section 6.1.E).\n"
        << "   Complexity: Push O(1) amort. | Pop/Top O(1) | Space O(n)\n\n"
        << "6. merge_sort<T>\n"
        << "   Why: Predictable worst-case O(T log T) stable sorting to rank\n"
        << "        recurring templates by frequency (SRS Section 6.1.D).\n"
        << "   Complexity: Best/Avg/Worst O(T log T) | Aux Space O(T)\n\n"
        << "7. Core Pipeline Algorithms (N = file bytes, W = 32 KB window):\n"
        << "   - Preprocessor (deterministic FSM): O(N) time | O(N) space\n"
        << "   - IRSerializer (LEB128 VarInt):     O(M) time | O(M) space\n"
        << "   - LZ77Engine (trigram hash chain):  O(N) typical, O(N*64) worst\n"
        << "   - BinaryFormat (IEEE CRC32):        O(N) time | O(1) lookup table\n"
        << "   - Header-only stats inspection:     O(1) time (reads 48 B header)\n"
        << "=======================================================================\n";
}

/*
 * Method: ConsoleMenu::run_interactive
 *   Main interactive menu loop presenting options 0..7 with strict line-based
 *   validation and graceful EOF handling.
 */
int ConsoleMenu::run_interactive(istream& in, ostream& out) {
    while (true) {
        out << "\n============================================================\n"
            << "   ILCDE v1.0.0 - Intelligent Log Compression Engine\n"
            << "============================================================\n"
            << "  1. Compress a Log File (Intelligent / Baseline)\n"
            << "  2. Decompress an .ilcde Archive\n"
            << "  3. Inspect Archive Metadata (Header Stats)\n"
            << "  4. Compare Baseline vs. Intelligent Compression\n"
            << "  5. Verify Two Files Byte-for-Byte\n"
            << "  6. DSA Operations Explorer (Template Dictionary CRUD)\n"
            << "  7. View Data Structure Justifications & Time Complexity\n"
            << "  0. Exit\n"
            << "------------------------------------------------------------\n";

        int choice = 0;
        if (!read_validated_int(in, out, "Enter your choice (0-7): ", 0, 7, choice)) {
            return 0;
        }

        if (choice == 0) {
            out << "Exiting ILCDE. Goodbye!\n";
            return 0;
        } else if (choice == 1) {
            if (!handle_menu_compress(in, out)) {
                return 0;
            }
        } else if (choice == 2) {
            if (!handle_menu_decompress(in, out)) {
                return 0;
            }
        } else if (choice == 3) {
            if (!handle_menu_stats(in, out)) {
                return 0;
            }
        } else if (choice == 4) {
            if (!handle_menu_compare(in, out)) {
                return 0;
            }
        } else if (choice == 5) {
            if (!handle_menu_verify(in, out)) {
                return 0;
            }
        } else if (choice == 6) {
            run_dsa_explorer(in, out);
        } else if (choice == 7) {
            print_ds_justifications_and_complexity(out);
        }
    }
}
