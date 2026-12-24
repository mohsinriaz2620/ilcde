/*
 * File: src/cli_app.cpp
 * Purpose:
 *   Implements CLIApp subcommands for compression, decompression, header
 *   inspection, Baseline-vs-Intelligent comparison, and byte verification
 *   with strict input validation (SRS FR-12, FR-13, FR-14, NFR-03, UC-01..04).
 *
 * Key Idea:
 *   Every subcommand checks exact argument counts and option syntax before
 *   calling CompressionEngine or BenchmarkRunner. Numeric flags like
 *   --top N are validated digit-by-digit against overflow to avoid crashes
 *   or unexpected parsing on invalid inputs.
 *
 * Complexity Summary:
 *   - Parsing: O(argc); runtime dominated by the dispatched engine call.
 */

#include "cli/cli_app.hpp"

#include <climits>
#include <iomanip>
#include <iostream>
#include <string>

#include "cli/benchmark.hpp"
#include "cli/console_menu.hpp"
#include "core/binary_format.hpp"
#include "core/deduplicator.hpp"
#include "core/engine.hpp"
#include "core/log_record.hpp"
#include "core/streaming_processor.hpp"
#include "core/types.hpp"
#include "core/version.hpp"

using namespace std;
using namespace ilcde;

/*
 * Helper: parse_non_negative_size
 *   Strictly parses an ASCII decimal integer into out_value.
 *   Rejects empty strings, negative signs, non-digit characters, and overflow.
 */
static bool parse_non_negative_size(const string& text, size_t& out_value) {
    if (text.empty()) {
        return false;
    }

    size_t result = 0;
    const size_t max_safe = 1000000; /* Reasonable upper cap for --top rows. */
    for (size_t i = 0; i < text.size(); ++i) {
        char ch = text[i];
        if (ch < '0' || ch > '9') {
            return false;
        }
        size_t digit = (size_t)(ch - '0');
        if (result > (max_safe - digit) / 10) {
            return false;
        }
        result = result * 10 + digit;
    }

    out_value = result;
    return true;
}

/*
 * Helper: handle_compress
 *   Executes: ilcde compress <input.log> <output.ilcde> [--baseline] [--top N]
 */
static int handle_compress(int argc, char* argv[]) {
    if (argc < 4) {
        cerr << "Error: Missing arguments for 'compress'.\n"
             << "Usage: ilcde compress <input.log> <output.ilcde> [--baseline] [--top N]\n";
        return 1;
    }

    const string input_path = argv[2];
    const string output_path = argv[3];
    bool baseline_mode = false;
    size_t top_n = 5;

    for (int i = 4; i < argc; ++i) {
        string flag = argv[i];
        if (flag == "--baseline") {
            baseline_mode = true;
        } else if (flag == "--top") {
            if (i + 1 >= argc) {
                cerr << "Error: Flag '--top' requires a non-negative integer argument.\n";
                return 1;
            }
            string num_text = argv[i + 1];
            if (!parse_non_negative_size(num_text, top_n)) {
                cerr << "Error: Invalid value for '--top': '" << num_text
                     << "' (expected integer 0..1000000).\n";
                return 1;
            }
            ++i;
        } else {
            cerr << "Error: Unknown option for 'compress': " << flag << "\n";
            return 1;
        }
    }

    CompressionStats stats;
    string err;

    if (baseline_mode) {
        if (!CompressionEngine::compress_file_baseline(input_path, output_path, &stats, err)) {
            cerr << "Error: " << err << "\n";
            return 1;
        }
        cout << "Compressed (Baseline) -> " << output_path << "\n";
        stats.print_report();
    } else {
        DeduplicatedStream stream;
        if (!CompressionEngine::compress_file_intelligent(input_path,
                                                          output_path,
                                                          &stats,
                                                          err,
                                                          &stream)) {
            cerr << "Error: " << err << "\n";
            return 1;
        }
        cout << "Compressed (Intelligent) -> " << output_path << "\n";
        stats.print_report();
        if (top_n > 0 && !stream.templates.empty()) {
            cout << "\n";
            PatternDeduplicator::print_top_templates(stream, top_n);
        }
    }

    return 0;
}

/*
 * Helper: handle_decompress
 *   Executes: ilcde decompress <input.ilcde> <output.log>
 */
static int handle_decompress(int argc, char* argv[]) {
    if (argc != 4) {
        cerr << "Error: Invalid arguments for 'decompress'.\n"
             << "Usage: ilcde decompress <input.ilcde> <output.log>\n";
        return 1;
    }

    const string archive_path = argv[2];
    const string output_path = argv[3];
    DecompressionStats stats;
    string err;

    if (!CompressionEngine::decompress_file(archive_path, output_path, &stats, err)) {
        cerr << "Error: " << err << "\n";
        return 1;
    }

    cout << "Decompressed -> " << output_path << "\n";
    stats.print_report();
    return 0;
}

/*
 * Helper: handle_stats
 *   Executes: ilcde stats <input.ilcde> (O(1) header-only inspection).
 */
static int handle_stats(int argc, char* argv[]) {
    if (argc != 3) {
        cerr << "Error: Invalid arguments for 'stats'.\n"
             << "Usage: ilcde stats <input.ilcde>\n";
        return 1;
    }

    const string archive_path = argv[2];
    ArchiveHeader header;
    string err;

    if (!CompressionEngine::inspect_archive(archive_path, header, err)) {
        cerr << "Error: " << err << "\n";
        return 1;
    }

    header.print_info();
    if (!header.is_empty_file() && header.original_size > 0) {
        uint64_t total_archive = (uint64_t)ARCHIVE_HEADER_SIZE + header.compressed_size;
        double cr = (double)header.original_size / (double)total_archive;
        double ss = 100.0 * ((double)header.original_size - (double)total_archive) /
                    (double)header.original_size;
        cout << fixed << setprecision(2)
             << "  Compression ratio: " << cr << "x\n"
             << "  Space saved:       " << ss << " %\n";
    }
    return 0;
}

/*
 * Helper: handle_compare
 *   Executes: ilcde compare <input.log> (Baseline vs Intelligent table).
 */
static int handle_compare(int argc, char* argv[]) {
    if (argc != 3) {
        cerr << "Error: Invalid arguments for 'compare'.\n"
             << "Usage: ilcde compare <input.log>\n";
        return 1;
    }

    const string input_path = argv[2];
    ComparisonResult result;
    string err;

    if (!BenchmarkRunner::compare_file(input_path, result, err)) {
        cerr << "Error: " << err << "\n";
        return 1;
    }

    result.print_comparison_table();
    return 0;
}

/*
 * Helper: handle_verify
 *   Executes: ilcde verify <file_a> <file_b> (exact binary comparison).
 */
static int handle_verify(int argc, char* argv[]) {
    if (argc != 4) {
        cerr << "Error: Invalid arguments for 'verify'.\n"
             << "Usage: ilcde verify <file_a> <file_b>\n";
        return 1;
    }

    const string path_a = argv[2];
    const string path_b = argv[3];
    bool equal = false;
    string err;

    if (!CompressionEngine::verify_files_byte_equal(path_a, path_b, equal, err)) {
        cerr << "Error: " << err << "\n";
        return 1;
    }

    if (equal) {
        cout << "[MATCH] Files are 100% byte-for-byte identical.\n";
        return 0;
    }

    cout << "[MISMATCH] Files differ.\n";
    return 1;
}

/*
 * Helper: parse_sort_field_name
 *   Maps CLI --sort values to LogSortField.
 */
static bool parse_sort_field_name(const string& name, LogSortField& out_field) {
    if (name == "none") { out_field = SORT_NONE; return true; }
    if (name == "line") { out_field = SORT_LINE_NUMBER; return true; }
    if (name == "timestamp") { out_field = SORT_TIMESTAMP; return true; }
    if (name == "severity") { out_field = SORT_SEVERITY; return true; }
    if (name == "source") { out_field = SORT_SOURCE; return true; }
    return false;
}

/*
 * Helper: handle_analyze
 *   Executes streaming single-pass log analysis, filtering, sorting, and
 *   summary statistics reporting on arbitrarily large log files.
 */
static int handle_analyze(int argc, char* argv[]) {
    if (argc < 3) {
        cerr << "Error: Missing input log path for 'analyze'.\n"
             << "Usage: ilcde analyze <input.log> [--format F] [--min-severity S] "
             << "[--query Q] [--source SRC] [--malformed] [--duplicates] "
             << "[--sort none|line|timestamp|severity|source] [--desc] [--limit N] [--progress]\n";
        return 1;
    }

    const string input_path = argv[2];
    LogParseConfig parse_cfg;
    LogFilterCriteria filter;
    StreamOptions stream_opts;
    LogSortField sort_field = SORT_NONE;
    bool sort_desc = false;
    size_t display_limit = 0;

    for (int i = 3; i < argc; ++i) {
        string flag = argv[i];
        if (flag == "--format") {
            if (i + 1 >= argc || !parse_format_name(argv[i + 1], parse_cfg.format)) {
                cerr << "Error: Invalid value for '--format'. Expected auto|bracketed|iso|syslog|clf|kv|json|plain.\n";
                return 1;
            }
            ++i;
        } else if (flag == "--min-severity") {
            if (i + 1 >= argc) {
                cerr << "Error: '--min-severity' requires a severity level.\n";
                return 1;
            }
            LogSeverity sev = parse_severity_token(argv[i + 1]);
            if (sev == SEV_UNKNOWN) {
                cerr << "Error: Invalid severity '" << argv[i + 1] << "'.\n";
                return 1;
            }
            filter.min_severity = sev;
            ++i;
        } else if (flag == "--query") {
            if (i + 1 >= argc) {
                cerr << "Error: '--query' requires a search string.\n";
                return 1;
            }
            filter.substring_query = argv[i + 1];
            ++i;
        } else if (flag == "--source") {
            if (i + 1 >= argc) {
                cerr << "Error: '--source' requires a source filter string.\n";
                return 1;
            }
            filter.source_filter = argv[i + 1];
            ++i;
        } else if (flag == "--malformed") {
            filter.only_malformed = true;
        } else if (flag == "--duplicates") {
            filter.only_duplicates = true;
        } else if (flag == "--sort") {
            if (i + 1 >= argc || !parse_sort_field_name(argv[i + 1], sort_field)) {
                cerr << "Error: Invalid value for '--sort'. Expected none|line|timestamp|severity|source.\n";
                return 1;
            }
            ++i;
        } else if (flag == "--desc") {
            sort_desc = true;
        } else if (flag == "--limit") {
            if (i + 1 >= argc || !parse_non_negative_size(argv[i + 1], display_limit)) {
                cerr << "Error: Invalid value for '--limit'.\n";
                return 1;
            }
            ++i;
        } else if (flag == "--progress") {
            stream_opts.print_progress = true;
        } else {
            cerr << "Error: Unknown option for 'analyze': " << flag << "\n";
            return 1;
        }
    }

    const bool collect = (display_limit > 0 || sort_field != SORT_NONE);
    if (collect && display_limit > 0 && sort_field == SORT_NONE) {
        stream_opts.collect_limit = display_limit;
    }

    DynamicArray<LogRecord> matched;
    LogAggregateStats stats;
    string err;
    if (!StreamingLogProcessor::analyze_file(input_path,
                                             parse_cfg,
                                             filter,
                                             stream_opts,
                                             stats,
                                             err,
                                             collect ? &matched : nullptr)) {
        cerr << "Error: " << err << "\n";
        return 1;
    }

    stats.print_summary();

    if (collect && !matched.empty()) {
        if (sort_field != SORT_NONE) {
            StreamingLogProcessor::sort_records(matched, sort_field, sort_desc);
        }
        size_t show = (display_limit > 0 && display_limit < matched.size())
                          ? display_limit
                          : matched.size();
        if (show > 50 && display_limit == 0) {
            show = 50;
        }
        cout << "\nShowing " << show << " of " << matched.size() << " collected records:\n";
        for (size_t i = 0; i < show; ++i) {
            matched[i].print_compact();
        }
    }

    return 0;
}

/* -------------------- CLIApp Public Methods -------------------- */

void CLIApp::print_version() {
    cout << "ILCDE v" << ILCDE_VERSION_STRING
         << " - Intelligent Log Compression and Deduplication Engine\n";
}

void CLIApp::print_usage() {
    cout << "ILCDE v" << ILCDE_VERSION_STRING
         << " - Intelligent Log Compression and Deduplication Engine\n"
         << "Usage:\n"
         << "  ilcde                       (launch interactive menu-driven UI)\n"
         << "  ilcde menu                  (launch interactive menu-driven UI)\n"
         << "  ilcde compress <input.log> <output.ilcde> [--baseline] [--top N]\n"
         << "  ilcde decompress <input.ilcde> <output.log>\n"
         << "  ilcde stats <input.ilcde>\n"
         << "  ilcde compare <input.log>\n"
         << "  ilcde verify <file_a> <file_b>\n"
         << "  ilcde analyze <input.log> [--format F] [--min-severity S] [--query Q]\n"
         << "                            [--source SRC] [--malformed] [--duplicates]\n"
         << "                            [--sort F] [--desc] [--limit N] [--progress]\n"
         << "  ilcde --version | -v\n"
         << "  ilcde --help | -h\n";
}

/*
 * Method: CLIApp::run
 *   Dispatches argv[1] to the matching subcommand handler, or launches the
 *   interactive menu-driven ConsoleMenu when called with no args or 'menu'.
 */
int CLIApp::run(int argc, char* argv[]) {
    if (argc < 2) {
        return ConsoleMenu::run_interactive();
    }

    const string cmd = argv[1];
    if (cmd == "menu" || cmd == "--menu") {
        return ConsoleMenu::run_interactive();
    }
    if (cmd == "--version" || cmd == "-v") {
        print_version();
        return 0;
    }
    if (cmd == "--help" || cmd == "-h" || cmd == "help") {
        print_usage();
        return 0;
    }
    if (cmd == "compress") {
        return handle_compress(argc, argv);
    }
    if (cmd == "decompress") {
        return handle_decompress(argc, argv);
    }
    if (cmd == "stats") {
        return handle_stats(argc, argv);
    }
    if (cmd == "compare") {
        return handle_compare(argc, argv);
    }
    if (cmd == "verify") {
        return handle_verify(argc, argv);
    }
    if (cmd == "analyze") {
        return handle_analyze(argc, argv);
    }

    cerr << "Error: Unknown command '" << cmd << "'.\n\n";
    print_usage();
    return 1;
}
