#include "mila/analyzer.hpp"
#include "mila/evaluation.hpp"
#include "mila/tokenizer.hpp"

#include <charconv>
#include <cmath>
#include <iostream>
#include <string>
#include <string_view>

namespace {

std::string escape_spelling(const std::string& value) {
  std::string out;
  for (unsigned char ch : value) {
    switch (ch) {
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (ch < 0x20 || ch == 0x7f) {
          constexpr char kHex[] = "0123456789abcdef";
          out += "\\x";
          out.push_back(kHex[ch >> 4]);
          out.push_back(kHex[ch & 0x0f]);
        } else {
          out.push_back(static_cast<char>(ch));
        }
        break;
    }
  }
  return out;
}

const char* severity_name(mila::Diagnostic::Severity severity) {
  switch (severity) {
    case mila::Diagnostic::Severity::Warning:
      return "warning";
    case mila::Diagnostic::Severity::Error:
      return "error";
    case mila::Diagnostic::Severity::Fatal:
      return "fatal";
  }
  return "warning";
}

void print_usage() {
  std::cerr
      << "Usage:\n"
      << "  mila tokenize FILE [FILE ...]\n"
      << "  mila analyze --current DIR --output DIR [--historical DIR] [--starter FILE ...]\n"
      << "               [--threads N (0=auto)] [--kgram-size K (default 10)] [--threshold T (default 0.0)]\n"
      << "               [--normalization local|consistent|structural (default local)]\n"
      << "               [--mode exact|approximate (default exact)] [--max-gap G (default 6)] [--containment-threshold T]\n"
      << "  mila evaluate --dataset DIR [--split dev|test|all (default test)] [--starter FILE ...]\n"
      << "                [--kgram-size K (default 10)] [--threshold T (default 0.25)]\n"
      << "                [--normalization local|consistent|structural (default local)]\n"
      << "                [--mode exact|approximate (default exact)] [--max-gap G (default 6)] [--containment-threshold T]\n";
}

template <class Int>
bool parse_uint(std::string_view text, Int& out) {
  if (text.empty()) {
    return false;
  }
  const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
  return ec == std::errc{} && end == text.data() + text.size();
}

bool parse_double(std::string_view text, double& out) {
  if (text.empty()) {
    return false;
  }
  const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
  return ec == std::errc{} && end == text.data() + text.size() && std::isfinite(out);
}

bool parse_normalization(std::string_view text, mila::NormalizationMode& out) {
  if (text == "consistent") {
    out = mila::NormalizationMode::Consistent;
    return true;
  }
  if (text == "structural") {
    out = mila::NormalizationMode::Structural;
    return true;
  }
  if (text == "local") {
    out = mila::NormalizationMode::LocalConsistent;
    return true;
  }
  return false;
}

bool parse_match_mode(std::string_view text, mila::MatchMode& out) {
  if (text == "exact") {
    out = mila::MatchMode::Exact;
    return true;
  }
  if (text == "approximate") {
    out = mila::MatchMode::Approximate;
    return true;
  }
  return false;
}

bool next_arg(int& index, int argc, char** argv, std::string_view& out) {
  if (index + 1 >= argc) {
    return false;
  }
  out = argv[++index];
  return true;
}

int cmd_tokenize(int argc, char** argv) {
  if (argc == 3 && (std::string_view(argv[2]) == "--help" || std::string_view(argv[2]) == "-h")) {
    print_usage();
    return 0;
  }
  if (argc < 3) {
    print_usage();
    return 2;
  }

  bool failed = false;
  bool end_options = false;
  for (int i = 2; i < argc; ++i) {
    if (!end_options && std::string_view(argv[i]) == "--") {
      end_options = true;
      continue;
    }
    if (!end_options && argv[i][0] == '-') {
      std::cerr << "Unknown option: " << argv[i] << '\n';
      print_usage();
      return 2;
    }

    const std::string path = argv[i];
    const auto result = mila::tokenize_file(path);

    for (const auto& diag : result.diagnostics) {
      std::cerr << path;
      if (diag.line > 0 || diag.column > 0) {
        std::cerr << ':' << diag.line << ':' << diag.column;
      }
      std::cerr << ": " << severity_name(diag.severity)
                << " [" << diag.category << "]: " << diag.message << '\n';
    }

    if (!result.ok) {
      bool already_shown = false;
      for (const auto& diag : result.diagnostics) {
        already_shown |= (diag.message == result.error);
      }
      if (!already_shown) {
        std::cerr << path << ": " << result.error << '\n';
      }
      failed = true;
      continue;
    }

    for (const auto& token : result.tokens) {
      std::cout << path << ':' << token.line << ':' << token.column << ' '
                << mila::to_string(token.kind) << ' ' << escape_spelling(token.spelling) << '\n';
    }
  }

  return failed ? 1 : 0;
}

int cmd_analyze(int argc, char** argv) {
  mila::AnalysisOptions options;
  bool max_gap_specified = false;

  for (int i = 2; i < argc; ++i) {
    const std::string_view opt = argv[i];
    if (opt == "--help" || opt == "-h") {
      print_usage();
      return 0;
    }
    std::string_view val;

    if (opt == "--current") {
      if (!next_arg(i, argc, argv, val)) {
        std::cerr << "mila analyze: missing value for " << opt << '\n';
        return 2;
      }
      options.current_dir = val;
    } else if (opt == "--historical") {
      if (!next_arg(i, argc, argv, val)) {
        std::cerr << "mila analyze: invalid or missing value for " << opt << '\n';
        return 2;
      }
      options.historical_dir = std::filesystem::path(val);
    } else if (opt == "--output") {
      if (!next_arg(i, argc, argv, val)) {
        std::cerr << "mila analyze: invalid or missing value for " << opt << '\n';
        return 2;
      }
      options.output_dir = val;
    } else if (opt == "--starter") {
      if (!next_arg(i, argc, argv, val)) {
        std::cerr << "mila analyze: invalid or missing value for " << opt << '\n';
        return 2;
      }
      options.starter_files.emplace_back(val);
    } else if (opt == "--threads") {
      if (!next_arg(i, argc, argv, val) || !parse_uint(val, options.threads)) {
        std::cerr << "mila analyze: invalid or missing value for " << opt << '\n';
        return 2;
      }
    } else if (opt == "--kgram-size") {
      if (!next_arg(i, argc, argv, val) || !parse_uint(val, options.kgram_size) || options.kgram_size == 0) {
        std::cerr << "mila analyze: invalid or missing value for " << opt << '\n';
        return 2;
      }
    } else if (opt == "--max-gap") {
      max_gap_specified = true;
      if (!next_arg(i, argc, argv, val) || !parse_uint(val, options.max_gap)) {
        std::cerr << "mila analyze: invalid or missing value for " << opt << '\n';
        return 2;
      }
    } else if (opt == "--threshold") {
      if (!next_arg(i, argc, argv, val) || !parse_double(val, options.threshold) ||
          options.threshold < 0.0 || options.threshold > 1.0) {
        std::cerr << "mila analyze: invalid or missing value for " << opt << '\n';
        return 2;
      }
    } else if (opt == "--containment-threshold") {
      double threshold = 0.0;
      if (!next_arg(i, argc, argv, val) || !parse_double(val, threshold) ||
          threshold < 0.0 || threshold > 1.0) {
        std::cerr << "mila analyze: invalid containment threshold\n";
        return 2;
      }
      options.containment_threshold = threshold;
    } else if (opt == "--normalization") {
      if (!next_arg(i, argc, argv, val) || !parse_normalization(val, options.normalization)) {
        std::cerr << "mila analyze: invalid or missing value for " << opt << '\n';
        return 2;
      }
    } else if (opt == "--mode") {
      if (!next_arg(i, argc, argv, val) || !parse_match_mode(val, options.match_mode)) {
        std::cerr << "mila analyze: invalid or missing value for " << opt << '\n';
        return 2;
      }
    } else {
      std::cerr << "mila analyze: unknown option " << opt << '\n';
      return 2;
    }
  }

  if (options.current_dir.empty() || options.output_dir.empty()) {
    std::cerr << "mila analyze: --current and --output are required\n";
    return 2;
  }

  if (options.match_mode == mila::MatchMode::Exact && max_gap_specified) {
    std::cerr << "warning: --max-gap is ignored in exact mode\n";
  }

  try {
    const auto summary = mila::run_analysis(options);
    std::cout << "preprocess_ms=" << summary.preprocess_ms
              << " compare_ms=" << summary.compare_ms
              << " total_ms=" << summary.total_ms
              << " threads=" << summary.threads_used
              << " normalization=" << mila::to_string(summary.normalization)
              << " mode=" << mila::to_string(summary.match_mode)
              << " pairs_compared=" << summary.pairs_compared
              << " pairs_reported=" << summary.pairs_reported
              << " skipped=" << summary.skipped_or_failed
              << " output=" << summary.output_dir.string() << '\n';
    return 0;
  } catch (const std::exception& err) {
    std::cerr << "mila analyze: " << err.what() << '\n';
    return 1;
  }
}

int cmd_evaluate(int argc, char** argv) {
  mila::EvaluationOptions options;
  bool max_gap_explicit = false;

  for (int i = 2; i < argc; ++i) {
    const std::string_view opt = argv[i];
    if (opt == "--help" || opt == "-h") {
      print_usage();
      return 0;
    }
    std::string_view val;

    if (opt == "--dataset") {
      if (!next_arg(i, argc, argv, val)) {
        std::cerr << "mila evaluate: invalid or missing value for " << opt << '\n';
        return 2;
      }
      options.dataset_dir = val;
    } else if (opt == "--split") {
      if (!next_arg(i, argc, argv, val)) {
        std::cerr << "mila evaluate: invalid or missing value for " << opt << '\n';
        return 2;
      }
      options.split = val;
    } else if (opt == "--starter") {
      if (!next_arg(i, argc, argv, val)) {
        std::cerr << "mila evaluate: invalid or missing value for " << opt << '\n';
        return 2;
      }
      options.starter_files.emplace_back(val);
    } else if (opt == "--kgram-size") {
      if (!next_arg(i, argc, argv, val) || !parse_uint(val, options.kgram_size) || options.kgram_size == 0) {
        std::cerr << "mila evaluate: invalid or missing value for " << opt << '\n';
        return 2;
      }
    } else if (opt == "--max-gap") {
      if (!next_arg(i, argc, argv, val) || !parse_uint(val, options.max_gap)) {
        std::cerr << "mila evaluate: invalid or missing value for " << opt << '\n';
        return 2;
      }
      max_gap_explicit = true;
    } else if (opt == "--threshold") {
      if (!next_arg(i, argc, argv, val) || !parse_double(val, options.threshold) ||
          options.threshold < 0.0 || options.threshold > 1.0) {
        std::cerr << "mila evaluate: invalid or missing value for " << opt << '\n';
        return 2;
      }
    } else if (opt == "--containment-threshold") {
      double threshold = 0.0;
      if (!next_arg(i, argc, argv, val) || !parse_double(val, threshold) ||
          threshold < 0.0 || threshold > 1.0) {
        std::cerr << "mila evaluate: invalid containment threshold\n";
        return 2;
      }
      options.containment_threshold = threshold;
    } else if (opt == "--normalization") {
      if (!next_arg(i, argc, argv, val) || !parse_normalization(val, options.normalization)) {
        std::cerr << "mila evaluate: invalid or missing value for " << opt << '\n';
        return 2;
      }
    } else if (opt == "--mode") {
      if (!next_arg(i, argc, argv, val) || !parse_match_mode(val, options.match_mode)) {
        std::cerr << "mila evaluate: invalid or missing value for " << opt << '\n';
        return 2;
      }
    } else {
      std::cerr << "mila evaluate: unknown option " << opt << '\n';
      return 2;
    }
  }

  if (options.dataset_dir.empty()) {
    std::cerr << "mila evaluate: --dataset is required\n";
    return 2;
  }
  if (options.split != "dev" && options.split != "test" && options.split != "all") {
    std::cerr << "mila evaluate: invalid --split value\n";
    return 2;
  }
  if (max_gap_explicit && options.match_mode == mila::MatchMode::Exact) {
    std::cerr << "mila evaluate: warning: --max-gap is ignored in exact mode\n";
  }

  try {
    const auto result = mila::run_evaluation(options);
    const auto& metrics = result.overall;

    std::cout << "pairs=" << result.pairs_evaluated
              << " TP=" << metrics.matrix.tp
              << " FP=" << metrics.matrix.fp
              << " TN=" << metrics.matrix.tn
              << " FN=" << metrics.matrix.fn
              << " precision=" << metrics.precision
              << " recall=" << metrics.recall
              << " F1=" << metrics.f1 << '\n';

    for (const auto& [relationship, total] : result.relationship_total) {
      const auto hit_it = result.relationship_hits.find(relationship);
      const std::size_t hits = hit_it != result.relationship_hits.end() ? hit_it->second : 0;
      std::cout << relationship << ": " << hits << '/' << total << '\n';
    }

    for (const auto& err : result.errors) {
      std::cerr << err << '\n';
    }
    return result.errors.empty() ? 0 : 1;
  } catch (const std::exception& err) {
    std::cerr << "mila evaluate: " << err.what() << '\n';
    return 1;
  }
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    print_usage();
    return 2;
  }

  const std::string_view command = argv[1];
  if (command == "--help" || command == "-h") {
    print_usage();
    return 0;
  }
  if (command == "tokenize") {
    return cmd_tokenize(argc, argv);
  }
  if (command == "analyze") {
    return cmd_analyze(argc, argv);
  }
  if (command == "evaluate") {
    return cmd_evaluate(argc, argv);
  }

  print_usage();
  return 2;
}
