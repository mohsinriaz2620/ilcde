/*
 * File: src/deduplicator.cpp
 * Purpose:
 *   Implements PatternDeduplicator using Phase 1's non-template HashTable
 *   and stable merge_sort alongside Phase 2.2's Preprocessor
 *   (SRS FR-05, FR-06, FR-07, FR-08, Section 6.1.D).
 *
 * Key Idea:
 *   For every input log line:
 *     1. Look up its exact raw content in exact_line_table. If seen before,
 *        record (is_exact_dup = true, ref_id = first_entry_index) and store
 *        zero parameter strings.
 *     2. Otherwise, normalize the line via Preprocessor and look up its
 *        canonical template in template_table. Reuse the existing TemplateID
 *        on a match or allocate a new dictionary entry, then append the
 *        line's variable parameter values to param_pool.
 *
 * Complexity Summary:
 *   - deduplicate:               O(N) average time, O(N) space
 *   - expand_to_entries:         O(N) time, O(N) space
 *   - get_sorted_template_stats: O(T log T) time
 */

#include "core/deduplicator.hpp"

#include <iostream>
#include <string>

#include "core/preprocessor.hpp"
#include "ds/hash_table.hpp"
#include "ds/merge_sort.hpp"

using namespace std;
using namespace ilcde;

/*
 * Method: PatternDeduplicator::deduplicate
 *   Runs two-tier deduplication across raw_entries and populates out_stream.
 *   Also tracks entry_template_ids so exact duplicates increment the true
 *   occurrence count of the underlying template they belong to.
 */
void PatternDeduplicator::deduplicate(const DynamicArray<RawLogEntry>& raw_entries,
                                      DeduplicatedStream& out_stream,
                                      bool force_hash_collisions) {
    out_stream.clear();
    out_stream.total_entries = raw_entries.size();

    if (raw_entries.empty()) {
        return;
    }

    HashTable exact_line_table;
    HashTable template_table;
    if (force_hash_collisions) {
        exact_line_table.set_forced_hash_for_testing(true, 0xCAFEBABEULL);
        template_table.set_forced_hash_for_testing(true, 0xCAFEBABEULL);
    }

    /* Maps each entry index -> its underlying template_id for accurate counts. */
    DynamicArray<int> entry_template_ids;
    entry_template_ids.reserve(raw_entries.size());
    out_stream.records.reserve(raw_entries.size());

    for (size_t i = 0; i < raw_entries.size(); ++i) {
        const RawLogEntry& raw = raw_entries[i];

        /* Tier 1 (FR-06): Check exact raw content duplicate first. */
        int first_idx = -1;
        if (exact_line_table.try_get(raw.content, first_idx)) {
            out_stream.records.push_back(DedupRecord(true, first_idx, raw.ending));
            out_stream.exact_dup_count += 1;

            int tpl_id = entry_template_ids[(size_t)first_idx];
            out_stream.template_counts[(size_t)tpl_id] += 1;
            entry_template_ids.push_back(tpl_id);
            continue;
        }

        /* First time seeing this exact line content: remember its index. */
        exact_line_table.insert_or_assign(raw.content, (int)i);

        /* Tier 2 (FR-07 / FR-08): Normalize and index its template structure. */
        NormalizedEntry norm;
        Preprocessor::normalize_entry(raw, norm);

        int tpl_id = -1;
        if (template_table.try_get(norm.normalized_template, tpl_id)) {
            out_stream.template_repeat_count += 1;
            out_stream.template_counts[(size_t)tpl_id] += 1;
        } else {
            tpl_id = (int)out_stream.templates.size();
            template_table.insert_or_assign(norm.normalized_template, tpl_id);
            out_stream.templates.push_back(norm.normalized_template);
            out_stream.template_counts.push_back(1);
        }

        entry_template_ids.push_back(tpl_id);
        out_stream.records.push_back(DedupRecord(false, tpl_id, raw.ending));

        /* Store variable parameters contiguously for downstream LZ77 locality. */
        for (size_t p = 0; p < norm.params.size(); ++p) {
            out_stream.param_pool.push_back(norm.params[p]);
        }
    }
}

/*
 * Method: PatternDeduplicator::expand_to_entries
 *   Reconstructs every RawLogEntry in original sequence from out_stream:
 *     - Exact-dup records copy content from the referenced earlier entry.
 *     - Template records expand the template using consecutive values from
 *       param_pool via Preprocessor::reconstruct_line.
 *   Returns false with out_error if any reference or count is invalid.
 */
bool PatternDeduplicator::expand_to_entries(const DeduplicatedStream& stream,
                                            DynamicArray<RawLogEntry>& out_entries,
                                            string& out_error) {
    out_entries.clear();
    out_error.clear();
    out_entries.reserve(stream.records.size());

    size_t param_cursor = 0;

    for (size_t i = 0; i < stream.records.size(); ++i) {
        const DedupRecord& rec = stream.records[i];

        if (rec.ending < LE_NONE || rec.ending > LE_CR) {
            out_entries.clear();
            out_error = "Corrupted stream: invalid line-ending tag.";
            return false;
        }

        if (rec.is_exact_dup) {
            if (rec.ref_id < 0 || (size_t)rec.ref_id >= out_entries.size()) {
                out_entries.clear();
                out_error = "Corrupted stream: exact-duplicate reference out of bounds.";
                return false;
            }
            const string& prev_content = out_entries[(size_t)rec.ref_id].content;
            out_entries.push_back(RawLogEntry(prev_content, rec.ending));
        } else {
            if (rec.ref_id < 0 || (size_t)rec.ref_id >= stream.templates.size()) {
                out_entries.clear();
                out_error = "Corrupted stream: template ID out of bounds.";
                return false;
            }
            string rebuilt_content;
            if (!Preprocessor::reconstruct_line(stream.templates[(size_t)rec.ref_id],
                                                stream.param_pool,
                                                param_cursor,
                                                rebuilt_content,
                                                out_error)) {
                out_entries.clear();
                return false;
            }
            out_entries.push_back(RawLogEntry(rebuilt_content, rec.ending));
        }
    }

    if (param_cursor != stream.param_pool.size()) {
        out_entries.clear();
        out_error = "Corrupted stream: unconsumed parameter values remain.";
        return false;
    }

    return true;
}

/*
 * Method: PatternDeduplicator::get_sorted_template_stats
 *   Builds TemplateRankItem entries for every dictionary template and sorts
 *   them in descending frequency order using Phase 1's stable merge_sort.
 */
void PatternDeduplicator::get_sorted_template_stats(const DeduplicatedStream& stream,
                                                    DynamicArray<TemplateRankItem>& out_ranked) {
    out_ranked.clear();
    out_ranked.reserve(stream.templates.size());

    for (size_t t = 0; t < stream.templates.size(); ++t) {
        int occ_count = (t < stream.template_counts.size()) ? stream.template_counts[t] : 0;
        string display = Preprocessor::format_template_for_display(stream.templates[t]);
        out_ranked.push_back(TemplateRankItem((int)t, occ_count, display));
    }

    merge_sort(out_ranked);
}

/*
 * Method: PatternDeduplicator::print_top_templates
 *   Displays the top recurring templates sorted by occurrence count via cout.
 */
void PatternDeduplicator::print_top_templates(const DeduplicatedStream& stream,
                                              size_t max_rows) {
    DynamicArray<TemplateRankItem> ranked;
    get_sorted_template_stats(stream, ranked);

    size_t limit = (ranked.size() < max_rows) ? ranked.size() : max_rows;
    cout << "Top Templates (" << limit << " of " << ranked.size() << "):\n";
    for (size_t i = 0; i < limit; ++i) {
        cout << "  T" << ranked[i].template_id
             << " [" << ranked[i].count << "x] "
             << ranked[i].display_template << "\n";
    }
}
