#include "mila/analyzer.hpp"
#include "mila/evaluation.hpp"
#include "mila/tokenizer.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::string escape_spelling(const std::string& value) {
  std::string out;
  for (unsigned char ch : value) {
    if (ch == '\\') out += "\\\\";
    else if (ch == '\n') out += "\\n";
    else if (ch == '\r') out += "\\r";
    else if (ch == '\t') out += "\\t";
    else if (ch < 0x20 || ch == 0x7f) {
      char buf[5]{};
      std::snprintf(buf, sizeof(buf), "\\x%02x", ch);
      out += buf;
    } else {
      out.push_back(static_cast<char>(ch));
    }
  }
  return out;
}

const char* severity_name(mila::Diagnostic::Severity s) {
  return s == mila::Diagnostic::Severity::Fatal ? "fatal"
         : s == mila::Diagnostic::Severity::Error ? "error" : "warning";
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
  if (text.empty()) return false;
  const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
  return ec == std::errc{} && end == text.data() + text.size();
}

bool parse_unit_double(std::string_view text, double& out) {
  if (text.empty()) return false;
  const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
  return ec == std::errc{} && end == text.data() + text.size() &&
         std::isfinite(out) && out >= 0.0 && out <= 1.0;
}

bool next_arg(int& i, int argc, char** argv, std::string_view& out) {
  if (i + 1 >= argc) return false;
  out = argv[++i];
  return true;
}

struct CommonCliOpts {
  std::vector<std::filesystem::path> starter_files;
  std::size_t kgram_size = 10;
  std::size_t max_gap = 6;
  bool max_gap_explicit = false;
  double threshold = 0.0;
  std::optional<double> containment_threshold;
  mila::NormalizationMode normalization = mila::NormalizationMode::LocalConsistent;
  mila::MatchMode match_mode = mila::MatchMode::Exact;
};

// Returns 1 if consumed, 0 if not a common flag, or -1 on invalid value.
int parse_common_opt(std::string_view opt, int& i, int argc, char** argv, CommonCliOpts& c, const char* cmd) {
  std::string_view val;
  if (opt == "--starter") {
    if (!next_arg(i, argc, argv, val)) {
      std::cerr << cmd << ": invalid or missing value for " << opt << '\n';
      return -1;
    }
    c.starter_files.emplace_back(val);
    return 1;
  }
  if (opt == "--kgram-size") {
    if (!next_arg(i, argc, argv, val) || !parse_uint(val, c.kgram_size) || c.kgram_size == 0) {
      std::cerr << cmd << ": invalid or missing value for " << opt << '\n';
      return -1;
    }
    return 1;
  }
  if (opt == "--max-gap") {
    c.max_gap_explicit = true;
    if (!next_arg(i, argc, argv, val) || !parse_uint(val, c.max_gap)) {
      std::cerr << cmd << ": invalid or missing value for " << opt << '\n';
      return -1;
    }
    return 1;
  }
  if (opt == "--threshold") {
    if (!next_arg(i, argc, argv, val) || !parse_unit_double(val, c.threshold)) {
      std::cerr << cmd << ": invalid or missing value for " << opt << '\n';
      return -1;
    }
    return 1;
  }
  if (opt == "--containment-threshold") {
    double t = 0.0;
    if (!next_arg(i, argc, argv, val) || !parse_unit_double(val, t)) {
      std::cerr << cmd << ": invalid containment threshold\n";
      return -1;
    }
    c.containment_threshold = t;
    return 1;
  }
  if (opt == "--normalization") {
    if (!next_arg(i, argc, argv, val) ||
        (val != "local" && val != "consistent" && val != "structural")) {
      std::cerr << cmd << ": invalid or missing value for " << opt << '\n';
      return -1;
    }
    c.normalization = val == "consistent" ? mila::NormalizationMode::Consistent
                      : val == "structural" ? mila::NormalizationMode::Structural
                                            : mila::NormalizationMode::LocalConsistent;
    return 1;
  }
  if (opt == "--mode") {
    if (!next_arg(i, argc, argv, val) || (val != "exact" && val != "approximate")) {
      std::cerr << cmd << ": invalid or missing value for " << opt << '\n';
      return -1;
    }
    c.match_mode = val == "exact" ? mila::MatchMode::Exact : mila::MatchMode::Approximate;
    return 1;
  }
  return 0;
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

  bool failed = false, end_opts = false;
  for (int i = 2; i < argc; ++i) {
    if (!end_opts && std::string_view(argv[i]) == "--") {
      end_opts = true;
      continue;
    }
    if (!end_opts && argv[i][0] == '-') {
      std::cerr << "Unknown option: " << argv[i] << '\n';
      print_usage();
      return 2;
    }
    const std::string path = argv[i];
    const auto res = mila::tokenize_file(path);
    bool shown = false;
    for (const auto& d : res.diagnostics) {
      std::cerr << path;
      if (d.line > 0 || d.column > 0) std::cerr << ':' << d.line << ':' << d.column;
      std::cerr << ": " << severity_name(d.severity) << " [" << d.category << "]: " << d.message << '\n';
      shown |= (d.message == res.error);
    }
    if (!res.ok) {
      if (!shown) std::cerr << path << ": " << res.error << '\n';
      failed = true;
      continue;
    }
    for (const auto& t : res.tokens) {
      std::cout << path << ':' << t.line << ':' << t.column << ' '
                << mila::to_string(t.kind) << ' ' << escape_spelling(t.spelling) << '\n';
    }
  }
  return failed ? 1 : 0;
}

int cmd_analyze(int argc, char** argv) {
  mila::AnalysisOptions opts;
  CommonCliOpts c;
  for (int i = 2; i < argc; ++i) {
    const std::string_view opt = argv[i];
    if (opt == "--help" || opt == "-h") {
      print_usage();
      return 0;
    }
    const int rc = parse_common_opt(opt, i, argc, argv, c, "mila analyze");
    if (rc < 0) return 2;
    if (rc > 0) continue;
    std::string_view val;
    if (opt == "--current" && next_arg(i, argc, argv, val)) opts.current_dir = val;
    else if (opt == "--historical" && next_arg(i, argc, argv, val)) opts.historical_dir = std::filesystem::path(val);
    else if (opt == "--output" && next_arg(i, argc, argv, val)) opts.output_dir = val;
    else if (opt == "--threads" && next_arg(i, argc, argv, val) && parse_uint(val, opts.threads)) {}
    else {
      std::cerr << "mila analyze: invalid option or value: " << opt << '\n';
      return 2;
    }
  }
  if (opts.current_dir.empty() || opts.output_dir.empty()) {
    std::cerr << "mila analyze: --current and --output are required\n";
    return 2;
  }
  if (c.match_mode == mila::MatchMode::Exact && c.max_gap_explicit) {
    std::cerr << "warning: --max-gap is ignored in exact mode\n";
  }
  opts.starter_files = std::move(c.starter_files);
  opts.kgram_size = c.kgram_size;
  opts.max_gap = c.max_gap;
  opts.threshold = c.threshold;
  opts.containment_threshold = c.containment_threshold;
  opts.normalization = c.normalization;
  opts.match_mode = c.match_mode;

  try {
    const auto s = mila::run_analysis(opts);
    std::cout << "preprocess_ms=" << s.preprocess_ms << " compare_ms=" << s.compare_ms
              << " total_ms=" << s.total_ms << " threads=" << s.threads_used
              << " normalization=" << mila::to_string(s.normalization)
              << " mode=" << mila::to_string(s.match_mode)
              << " pairs_compared=" << s.pairs_compared << " pairs_reported=" << s.pairs_reported
              << " skipped=" << s.skipped_or_failed << " output=" << s.output_dir.string() << '\n';
    return 0;
  } catch (const std::exception& err) {
    std::cerr << "mila analyze: " << err.what() << '\n';
    return 1;
  }
}

int cmd_evaluate(int argc, char** argv) {
  mila::EvaluationOptions opts;
  CommonCliOpts c;
  c.threshold = 0.25;
  for (int i = 2; i < argc; ++i) {
    const std::string_view opt = argv[i];
    if (opt == "--help" || opt == "-h") {
      print_usage();
      return 0;
    }
    const int rc = parse_common_opt(opt, i, argc, argv, c, "mila evaluate");
    if (rc < 0) return 2;
    if (rc > 0) continue;
    std::string_view val;
    if (opt == "--dataset" && next_arg(i, argc, argv, val)) opts.dataset_dir = val;
    else if (opt == "--split" && next_arg(i, argc, argv, val)) opts.split = val;
    else {
      std::cerr << "mila evaluate: invalid option or value: " << opt << '\n';
      return 2;
    }
  }
  if (opts.dataset_dir.empty()) {
    std::cerr << "mila evaluate: --dataset is required\n";
    return 2;
  }
  if (opts.split != "dev" && opts.split != "test" && opts.split != "all") {
    std::cerr << "mila evaluate: invalid --split value\n";
    return 2;
  }
  if (c.match_mode == mila::MatchMode::Exact && c.max_gap_explicit) {
    std::cerr << "mila evaluate: warning: --max-gap is ignored in exact mode\n";
  }
  opts.starter_files = std::move(c.starter_files);
  opts.kgram_size = c.kgram_size;
  opts.max_gap = c.max_gap;
  opts.threshold = c.threshold;
  opts.containment_threshold = c.containment_threshold;
  opts.normalization = c.normalization;
  opts.match_mode = c.match_mode;

  try {
    const auto res = mila::run_evaluation(opts);
    const auto& m = res.overall;
    std::cout << "pairs=" << res.pairs_evaluated
              << " TP=" << m.matrix.tp << " FP=" << m.matrix.fp
              << " TN=" << m.matrix.tn << " FN=" << m.matrix.fn
              << " precision=" << m.precision << " recall=" << m.recall << " F1=" << m.f1 << '\n';
    for (const auto& [rel, total] : res.relationship_total) {
      const auto it = res.relationship_hits.find(rel);
      std::cout << rel << ": " << (it != res.relationship_hits.end() ? it->second : 0) << '/' << total << '\n';
    }
    for (const auto& err : res.errors) std::cerr << err << '\n';
    return res.errors.empty() ? 0 : 1;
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
  const std::string_view cmd = argv[1];
  if (cmd == "--help" || cmd == "-h") {
    print_usage();
    return 0;
  }
  if (cmd == "tokenize") return cmd_tokenize(argc, argv);
  if (cmd == "analyze") return cmd_analyze(argc, argv);
  if (cmd == "evaluate") return cmd_evaluate(argc, argv);
  print_usage();
  return 2;
}
