/*
 * File: include/cli/benchmark.hpp
 * Purpose:
 *   Declares ComparisonResult and BenchmarkRunner to execute side-by-side
 *   performance comparisons between Baseline (Raw LZ77) and Intelligent
 *   (Dedup + IR + LZ77) compression on any supported log file
 *   (SRS FR-13, UC-04, Section 9.3).
 *
 * Key Idea:
 *   Runs both pipelines on the same input file, decompresses both outputs
 *   to measure decompression speed and confirm byte-exact identity, always
 *   removes temporary files before returning, and prints a formatted table.
 *
 * Complexity Summary:
 *   - compare_file: O(N) average/typical time, O(N) space
 */

#ifndef ILCDE_CLI_BENCHMARK_HPP
#define ILCDE_CLI_BENCHMARK_HPP

#include <iostream>
#include <string>

#include "core/engine.hpp"

namespace ilcde {

using namespace std;

/*
 * Struct: ComparisonResult
 *   Holds full compression, decompression, and byte-exact verification
 *   results for both Baseline and Intelligent pipelines on one input file.
 */
struct ComparisonResult {
    string input_path;
    CompressionStats baseline_comp;
    DecompressionStats baseline_decomp;
    CompressionStats intelligent_comp;
    DecompressionStats intelligent_decomp;
    bool baseline_byte_exact;
    bool intelligent_byte_exact;

    /* Default constructor: initializes all stats and verification flags. */
    ComparisonResult();

    /* Resets all fields to default values. */
    void clear();

    /* Prints a readable side-by-side Baseline vs Intelligent table via cout. */
    void print_comparison_table() const;
};

/*
 * Class: BenchmarkRunner
 *   Concrete utility class (no templates) orchestrating comparative
 *   benchmarks between raw LZ77 and ILCDE intelligent compression.
 */
class BenchmarkRunner {
public:
    /*
     * Method: compare_file
     *   Compresses and decompresses input_path using both Baseline and
     *   Intelligent modes, verifies exact byte equality for both, cleans up
     *   all temporary files on every exit path, and populates out_result.
     */
    static bool compare_file(const string& input_path,
                             ComparisonResult& out_result,
                             string& out_error);
};

}  // namespace ilcde

#endif  // ILCDE_CLI_BENCHMARK_HPP
