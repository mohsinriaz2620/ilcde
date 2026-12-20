/*
 * File: include/core/deduplicator.hpp
 * Purpose:
 *   Declares the PatternDeduplicator module performing two-tier intelligent
 *   log deduplication (SRS FR-05, FR-06, FR-07, FR-08, Section 6.1.D):
 *     - Tier 1: Exact duplicate line detection (EXACT_DUP back-reference)
 *     - Tier 2: Template-based deduplication (shared template dictionary +
 *               contiguous parameter pool)
 *
 * Key Idea:
 *   Uses two instances of our Phase 1 non-template HashTable (64-bit FNV-1a
 *   + separate chaining + full key equality checks to prevent hash collision
 *   errors per FR-05). Templates are ranked by frequency using our Phase 1
 *   stable merge_sort for reporting and demonstration.
 *
 * Complexity Summary:
 *   - deduplicate:              O(N) average time, O(N) space
 *   - expand_to_entries:        O(N) time, O(N) space
 *   - get_sorted_template_stats: O(T log T) time (T = unique templates)
 */

#ifndef ILCDE_CORE_DEDUPLICATOR_HPP
#define ILCDE_CORE_DEDUPLICATOR_HPP

#include <cstddef>
#include <iostream>
#include <string>

#include "core/types.hpp"
#include "ds/dynamic_array.hpp"

namespace ilcde {

using namespace std;

/*
 * Struct: TemplateRankItem
 *   Holds one template's ID, total occurrence count (including exact
 *   duplicates that share that template), and readable display string.
 *   operator< orders items by descending count so merge_sort puts the
 *   most frequent templates first.
 */
struct TemplateRankItem {
    int template_id;
    int count;
    string display_template;

    /* Default constructor: initializes an empty rank item. */
    TemplateRankItem() : template_id(0), count(0), display_template("") {}

    /* Parameterized constructor storing ID, frequency, and display text. */
    TemplateRankItem(int id, int occ_count, const string& text)
        : template_id(id), count(occ_count), display_template(text) {}

    /*
     * Operator<:
     *   Sorts higher occurrence counts first; breaks ties by ascending
     *   template_id so report ordering is deterministic.
     */
    bool operator<(const TemplateRankItem& other) const {
        if (count != other.count) {
            return count > other.count;
        }
        return template_id < other.template_id;
    }
};

/*
 * Class: PatternDeduplicator
 *   Concrete utility class (no templates) combining exact-line indexing,
 *   Preprocessor normalization, template dictionary indexing, expansion
 *   back to RawLogEntry objects, and frequency-sorted template reporting.
 */
class PatternDeduplicator {
public:
    /*
     * Method: deduplicate
     *   Processes raw_entries sequentially into a compact DeduplicatedStream.
     *   When force_hash_collisions is true, both internal HashTables force
     *   every key onto the same hash bucket so FR-05 collision handling can
     *   be verified end-to-end without template parameters.
     */
    static void deduplicate(const DynamicArray<RawLogEntry>& raw_entries,
                            DeduplicatedStream& out_stream,
                            bool force_hash_collisions = false);

    /*
     * Method: expand_to_entries
     *   Reconstructs the exact sequence of RawLogEntry objects from a
     *   DeduplicatedStream. Validates every back-reference, template ID,
     *   line ending, and parameter cursor, returning false on corruption.
     */
    static bool expand_to_entries(const DeduplicatedStream& stream,
                                  DynamicArray<RawLogEntry>& out_entries,
                                  string& out_error);

    /*
     * Method: get_sorted_template_stats
     *   Collects all dictionary templates with their total frequencies and
     *   sorts them in descending frequency order via Phase 1 merge_sort.
     */
    static void get_sorted_template_stats(const DeduplicatedStream& stream,
                                          DynamicArray<TemplateRankItem>& out_ranked);

    /*
     * Method: print_top_templates
     *   Prints up to max_rows most frequent templates via cout for CLI
     *   inspection and live project demonstrations.
     */
    static void print_top_templates(const DeduplicatedStream& stream,
                                    size_t max_rows = 10);
};

}  // namespace ilcde

#endif  // ILCDE_CORE_DEDUPLICATOR_HPP
