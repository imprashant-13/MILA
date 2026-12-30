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
      << "               [--threads N] [--kgram-size K] [--threshold T]\n"
      << "               [--normalization local|consistent|structural]\n"
      << "               [--mode exact|approximate] [--max-gap G]\n"
      << "  mila evaluate --dataset DIR [--split dev|test|all] [--starter FILE ...]\n"
      << "                [--kgram-size K] [--threshold T]\n"
      << "                [--normalization local|consistent|structural]\n"
      << "                [--mode exact|approximate] [--max-gap G]\n";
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
  if (argc < 3) {
    print_usage();
    return 2;
  }

  bool failed = false;
  for (int i = 2; i < argc; ++i) {
    if (argv[i][0] == '-') {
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

  for (int i = 2; i < argc; ++i) {
    const std::string_view opt = argv[i];
    std::string_view val;

    if (opt == "--current") {
      if (!next_arg(i, argc, argv, val)) {
        print_usage();
        return 2;
      }
      options.current_dir = val;
    } else if (opt == "--historical") {
      if (!next_arg(i, argc, argv, val)) {
        print_usage();
        return 2;
      }
      options.historical_dir = std::filesystem::path(val);
    } else if (opt == "--output") {
      if (!next_arg(i, argc, argv, val)) {
        print_usage();
        return 2;
      }
      options.output_dir = val;
    } else if (opt == "--starter") {
      if (!next_arg(i, argc, argv, val)) {
        print_usage();
        return 2;
      }
      options.starter_files.emplace_back(val);
    } else if (opt == "--threads") {
      if (!next_arg(i, argc, argv, val) || !parse_uint(val, options.threads) || options.threads == 0) {
        print_usage();
        return 2;
      }
    } else if (opt == "--kgram-size") {
      if (!next_arg(i, argc, argv, val) || !parse_uint(val, options.kgram_size) || options.kgram_size == 0) {
        print_usage();
        return 2;
      }
    } else if (opt == "--max-gap") {
      if (!next_arg(i, argc, argv, val) || !parse_uint(val, options.max_gap)) {
        print_usage();
        return 2;
      }
    } else if (opt == "--threshold") {
      if (!next_arg(i, argc, argv, val) || !parse_double(val, options.threshold) ||
          options.threshold < 0.0 || options.threshold > 1.0) {
        print_usage();
        return 2;
      }
    } else if (opt == "--normalization") {
      if (!next_arg(i, argc, argv, val) || !parse_normalization(val, options.normalization)) {
        print_usage();
        return 2;
      }
    } else if (opt == "--mode") {
      if (!next_arg(i, argc, argv, val) || !parse_match_mode(val, options.match_mode)) {
        print_usage();
        return 2;
      }
    } else {
      print_usage();
      return 2;
    }
  }

  if (options.current_dir.empty() || options.output_dir.empty()) {
    print_usage();
    return 2;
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

  for (int i = 2; i < argc; ++i) {
    const std::string_view opt = argv[i];
    std::string_view val;

    if (opt == "--dataset") {
      if (!next_arg(i, argc, argv, val)) {
        print_usage();
        return 2;
      }
      options.dataset_dir = val;
    } else if (opt == "--split") {
      if (!next_arg(i, argc, argv, val)) {
        print_usage();
        return 2;
      }
      options.split = val;
    } else if (opt == "--starter") {
      if (!next_arg(i, argc, argv, val)) {
        print_usage();
        return 2;
      }
      options.starter_files.emplace_back(val);
    } else if (opt == "--kgram-size") {
      if (!next_arg(i, argc, argv, val) || !parse_uint(val, options.kgram_size) || options.kgram_size == 0) {
        print_usage();
        return 2;
      }
    } else if (opt == "--max-gap") {
      if (!next_arg(i, argc, argv, val) || !parse_uint(val, options.max_gap)) {
        print_usage();
        return 2;
      }
    } else if (opt == "--threshold") {
      if (!next_arg(i, argc, argv, val) || !parse_double(val, options.threshold) ||
          options.threshold < 0.0 || options.threshold > 1.0) {
        print_usage();
        return 2;
      }
    } else if (opt == "--normalization") {
      if (!next_arg(i, argc, argv, val) || !parse_normalization(val, options.normalization)) {
        print_usage();
        return 2;
      }
    } else if (opt == "--mode") {
      if (!next_arg(i, argc, argv, val) || !parse_match_mode(val, options.match_mode)) {
        print_usage();
        return 2;
      }
    } else {
      print_usage();
      return 2;
    }
  }

  if (options.dataset_dir.empty() ||
      (options.split != "dev" && options.split != "test" && options.split != "all")) {
    print_usage();
    return 2;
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
