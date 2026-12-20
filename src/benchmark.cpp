/*
 * File: src/benchmark.cpp
 * Purpose:
 *   Implements ComparisonResult and BenchmarkRunner for side-by-side
 *   Baseline (Raw LZ77) vs Intelligent (Dedup + IR + LZ77) evaluation
 *   (SRS FR-13, UC-04, Section 9.3, Section 9.4).
 *
 * Key Idea:
 *   Temporary archives and restored files use names matched by .gitignore
 *   and are removed unconditionally before returning (success or error) so
 *   running 'compare' never leaves clutter behind in the workspace.
 *
 * Complexity Summary:
 *   - compare_file: O(N) time, O(N) space (N = input file byte size)
 */

#include "cli/benchmark.hpp"

#include <cstdio>
#include <iomanip>
#include <iostream>
#include <string>

using namespace std;
using namespace ilcde;

/*
 * Helper: cleanup_temp_files
 *   Removes all temporary benchmark archives and restored logs silently.
 */
static void cleanup_temp_files(const string& base_arc,
                               const string& intel_arc,
                               const string& base_out,
                               const string& intel_out) {
    remove(base_arc.c_str());
    remove(intel_arc.c_str());
    remove(base_out.c_str());
    remove(intel_out.c_str());
}

/* -------------------- ComparisonResult Methods -------------------- */

ComparisonResult::ComparisonResult()
    : input_path(""),
      baseline_comp(),
      baseline_decomp(),
      intelligent_comp(),
      intelligent_decomp(),
      baseline_byte_exact(false),
      intelligent_byte_exact(false) {}

void ComparisonResult::clear() {
    *this = ComparisonResult();
}

/*
 * Method: ComparisonResult::print_comparison_table
 *   Prints a neatly aligned side-by-side comparison table via cout along
 *   with an honest delta summary (noting when Intelligent mode beats
 *   Baseline or when metadata overhead dominates per SRS Section 9.4).
 */
void ComparisonResult::print_comparison_table() const {
    cout << "\n=======================================================================\n"
         << " ILCDE Benchmark Comparison: " << input_path << "\n"
         << "=======================================================================\n"
         << left << setw(27) << "Metric"
         << right << setw(20) << "Baseline (Raw LZ77)"
         << right << setw(22) << "Intelligent (ILCDE)" << "\n"
         << "-----------------------------------------------------------------------\n";

    cout << left << setw(27) << "Original size (B)"
         << right << setw(20) << baseline_comp.original_size
         << right << setw(22) << intelligent_comp.original_size << "\n";

    cout << left << setw(27) << "IR size pre-LZ77 (B)"
         << right << setw(20) << "N/A"
         << right << setw(22) << intelligent_comp.ir_size << "\n";

    cout << left << setw(27) << "Compressed payload (B)"
         << right << setw(20) << baseline_comp.compressed_payload_size
         << right << setw(22) << intelligent_comp.compressed_payload_size << "\n";

    cout << left << setw(27) << "Archive total size (B)"
         << right << setw(20) << baseline_comp.archive_total_size
         << right << setw(22) << intelligent_comp.archive_total_size << "\n";

    cout << fixed << setprecision(2);
    cout << left << setw(27) << "Compression ratio (CR)"
         << right << setw(19) << baseline_comp.compression_ratio << "x"
         << right << setw(21) << intelligent_comp.compression_ratio << "x\n";

    cout << left << setw(27) << "Space saved (SS%)"
         << right << setw(19) << baseline_comp.space_saved_pct << "%"
         << right << setw(21) << intelligent_comp.space_saved_pct << "%\n";

    cout << left << setw(27) << "Deduplication rate (DR%)"
         << right << setw(19) << baseline_comp.dedup_rate_pct << "%"
         << right << setw(21) << intelligent_comp.dedup_rate_pct << "%\n";

    cout << left << setw(27) << "Unique templates"
         << right << setw(20) << "N/A"
         << right << setw(22) << intelligent_comp.unique_templates << "\n";

    cout << left << setw(27) << "Exact duplicates"
         << right << setw(20) << "0"
         << right << setw(22) << intelligent_comp.exact_dup_count << "\n";

    cout << fixed << setprecision(3);
    cout << left << setw(27) << "Compress time (ms)"
         << right << setw(20) << baseline_comp.elapsed_ms
         << right << setw(22) << intelligent_comp.elapsed_ms << "\n";

    cout << left << setw(27) << "Decompress time (ms)"
         << right << setw(20) << baseline_decomp.elapsed_ms
         << right << setw(22) << intelligent_decomp.elapsed_ms << "\n";

    cout << fixed << setprecision(2);
    cout << left << setw(27) << "Compress throughput (MB/s)"
         << right << setw(20) << baseline_comp.throughput_mb_s
         << right << setw(22) << intelligent_comp.throughput_mb_s << "\n";

    cout << left << setw(27) << "Decomp throughput (MB/s)"
         << right << setw(20) << baseline_decomp.throughput_mb_s
         << right << setw(22) << intelligent_decomp.throughput_mb_s << "\n";

    cout << left << setw(27) << "Byte-exact lossless proof"
         << right << setw(20) << (baseline_byte_exact ? "PASS" : "FAIL")
         << right << setw(22) << (intelligent_byte_exact ? "PASS" : "FAIL") << "\n";

    cout << "-----------------------------------------------------------------------\n";

    if (baseline_comp.archive_total_size > 0) {
        long long diff = (long long)baseline_comp.archive_total_size -
                         (long long)intelligent_comp.archive_total_size;
        double pct = 100.0 * (double)diff / (double)baseline_comp.archive_total_size;
        if (diff > 0) {
            cout << "Summary: Intelligent mode saved " << diff << " B more than Baseline ("
                 << fixed << setprecision(2) << pct << "% smaller archive).\n";
        } else if (diff < 0) {
            cout << "Summary: Baseline was " << (-diff) << " B smaller than Intelligent ("
                 << fixed << setprecision(2) << (-pct) << "% metadata overhead; see SRS 9.4).\n";
        } else {
            cout << "Summary: Both modes produced identical archive sizes.\n";
        }
    }
    cout << "=======================================================================\n";
}

/* -------------------- BenchmarkRunner Methods -------------------- */

/*
 * Method: BenchmarkRunner::compare_file
 *   Runs both compression pipelines, decompresses both archives, confirms
 *   byte-for-byte identity against input_path, and always cleans up temps.
 */
bool BenchmarkRunner::compare_file(const string& input_path,
                                   ComparisonResult& out_result,
                                   string& out_error) {
    out_result.clear();
    out_error.clear();
    out_result.input_path = input_path;

    const string base_arc = "tmp_ilcde_cmp_base.ilcde";
    const string intel_arc = "tmp_ilcde_cmp_intel.ilcde";
    const string base_out = "tmp_ilcde_cmp_base.restored.log";
    const string intel_out = "tmp_ilcde_cmp_intel.restored.log";

    /* 1. Baseline compress -> decompress -> verify */
    if (!CompressionEngine::compress_file_baseline(input_path,
                                                   base_arc,
                                                   &out_result.baseline_comp,
                                                   out_error)) {
        cleanup_temp_files(base_arc, intel_arc, base_out, intel_out);
        return false;
    }

    if (!CompressionEngine::decompress_file(base_arc,
                                            base_out,
                                            &out_result.baseline_decomp,
                                            out_error)) {
        cleanup_temp_files(base_arc, intel_arc, base_out, intel_out);
        return false;
    }

    if (!CompressionEngine::verify_files_byte_equal(input_path,
                                                    base_out,
                                                    out_result.baseline_byte_exact,
                                                    out_error)) {
        cleanup_temp_files(base_arc, intel_arc, base_out, intel_out);
        return false;
    }

    /* 2. Intelligent compress -> decompress -> verify */
    if (!CompressionEngine::compress_file_intelligent(input_path,
                                                      intel_arc,
                                                      &out_result.intelligent_comp,
                                                      out_error)) {
        cleanup_temp_files(base_arc, intel_arc, base_out, intel_out);
        return false;
    }

    if (!CompressionEngine::decompress_file(intel_arc,
                                            intel_out,
                                            &out_result.intelligent_decomp,
                                            out_error)) {
        cleanup_temp_files(base_arc, intel_arc, base_out, intel_out);
        return false;
    }

    if (!CompressionEngine::verify_files_byte_equal(input_path,
                                                    intel_out,
                                                    out_result.intelligent_byte_exact,
                                                    out_error)) {
        cleanup_temp_files(base_arc, intel_arc, base_out, intel_out);
        return false;
    }

    cleanup_temp_files(base_arc, intel_arc, base_out, intel_out);

    if (!out_result.baseline_byte_exact || !out_result.intelligent_byte_exact) {
        out_error = "Lossless verification failed during benchmark comparison.";
        return false;
    }

    return true;
}
