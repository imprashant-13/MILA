#include "mila/analyzer.hpp"

#include "mila/thread_pool.hpp"
#include "mila/tokenizer.hpp"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <unordered_set>

namespace mila {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::size_t kTopPairsLimit = 10;

struct Submission {
  std::string id;
  std::filesystem::path path;
  bool historical = false;
  std::vector<NormalizedToken> tokens;
  std::vector<Fingerprint> fingerprints;
  std::vector<Fingerprint> anchor_fingerprints;
  std::vector<std::uint8_t> starter_mask;
  std::vector<std::string> warnings;
};

struct PairResult {
  std::size_t index_a = 0;
  std::size_t index_b = 0;
  ComparisonType type = ComparisonType::CurrentCurrent;
  PairMetrics metrics;
};

struct TempDirGuard {
  std::filesystem::path path;
  bool committed = false;

  ~TempDirGuard() {
    if (!committed && !path.empty()) {
      std::error_code ec;
      std::filesystem::remove_all(path, ec);
    }
  }
};

const char* comparison_type_name(ComparisonType type) {
  return type == ComparisonType::CurrentCurrent ? "current-current" : "current-historical";
}

std::string format_hex64(std::uint64_t value) {
  std::ostringstream out;
  out << std::hex << std::setfill('0') << std::setw(16) << value;
  return out.str();
}

std::string sanitize_id(std::string_view input) {
  std::string out;
  out.reserve(std::min<std::size_t>(input.size(), 80));

  for (unsigned char ch : input) {
    if (out.size() == 80) {
      break;
    }
    const bool safe =
        (ch >= 'A' && ch <= 'Z') ||
        (ch >= 'a' && ch <= 'z') ||
        (ch >= '0' && ch <= '9') ||
        ch == '.' || ch == '_' || ch == '-';
    out.push_back(safe ? static_cast<char>(ch) : '_');
  }

  return out.empty() ? "submission" : out;
}

bool pair_comes_before(const PairResult& lhs,
                       const PairResult& rhs,
                       const std::vector<Submission>& submissions) {
  if (lhs.metrics.similarity != rhs.metrics.similarity) {
    return lhs.metrics.similarity > rhs.metrics.similarity;
  }
  const auto& la = submissions[lhs.index_a];
  const auto& lb = submissions[lhs.index_b];
  const auto& ra = submissions[rhs.index_a];
  const auto& rb = submissions[rhs.index_b];
  return std::tie(la.id, lb.id, lhs.type) < std::tie(ra.id, rb.id, rhs.type);
}

void keep_top_pair(std::vector<PairResult>& top_pairs,
                   const PairResult& candidate,
                   const std::vector<Submission>& submissions) {
  if (top_pairs.size() < kTopPairsLimit) {
    top_pairs.push_back(candidate);
    std::sort(top_pairs.begin(), top_pairs.end(), [&](const PairResult& a, const PairResult& b) {
      return pair_comes_before(a, b, submissions);
    });
    return;
  }

  if (pair_comes_before(candidate, top_pairs.back(), submissions)) {
    top_pairs.back() = candidate;
    std::sort(top_pairs.begin(), top_pairs.end(), [&](const PairResult& a, const PairResult& b) {
      return pair_comes_before(a, b, submissions);
    });
  }
}

std::vector<std::filesystem::path> discover_cpp_files(const std::filesystem::path& dir,
                                                      std::vector<std::string>& errors,
                                                      std::size_t& discovered_count,
                                                      std::size_t& skipped_count) {
  std::vector<std::filesystem::path> files;
  std::error_code ec;

  for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const auto entry_path = it->path();
    std::error_code entry_ec;

    const bool is_dir = it->is_directory(entry_ec);
    if (entry_ec) {
      errors.push_back(entry_path.filename().string() + ": cannot inspect entry (" + entry_ec.message() + ")");
      ++skipped_count;
      continue;
    }
    if (is_dir) {
      continue;
    }

    const bool is_file = it->is_regular_file(entry_ec);
    if (entry_ec) {
      errors.push_back(entry_path.filename().string() + ": cannot inspect entry (" + entry_ec.message() + ")");
      ++skipped_count;
      continue;
    }
    if (!is_file) {
      errors.push_back(entry_path.filename().string() + ": skipped non-regular file");
      ++skipped_count;
      continue;
    }

    if (entry_path.extension() == ".cpp") {
      files.push_back(entry_path);
    } else {
      errors.push_back(entry_path.filename().string() + ": skipped non-.cpp file");
      ++skipped_count;
    }
  }

  if (ec) {
    throw std::runtime_error("cannot read input directory: " + dir.string());
  }

  std::sort(files.begin(), files.end(), [](const auto& lhs, const auto& rhs) {
    return lhs.filename().string() < rhs.filename().string();
  });

  discovered_count = files.size();
  return files;
}

Submission preprocess_submission(std::filesystem::path path,
                                 bool historical,
                                 std::size_t kgram_size,
                                 NormalizationMode normalization,
                                 const StarterFilter* starter_filter) {
  Submission submission;
  submission.id = path.filename().string();
  submission.path = std::move(path);
  submission.historical = historical;

  const auto tokenized = tokenize_file(submission.path);
  if (!tokenized.ok) {
    throw std::runtime_error(tokenized.error);
  }
  if (tokenized.is_empty) {
    throw std::runtime_error("empty file");
  }

  for (const auto& diagnostic : tokenized.diagnostics) {
    if (diagnostic.severity == Diagnostic::Severity::Warning) {
      submission.warnings.push_back(submission.id + ": " + diagnostic.message);
    }
  }
  submission.tokens = normalize_tokens(tokenized.tokens, normalization);
  submission.fingerprints = build_fingerprints(submission.tokens, kgram_size);
  const auto anchor_k = kgram_size >= 6 ? std::max<std::size_t>(4, kgram_size / 2) : kgram_size;
  submission.anchor_fingerprints = build_fingerprints(submission.tokens, anchor_k);

  if (starter_filter && !starter_filter->index.empty()) {
    submission.starter_mask = build_starter_mask(*starter_filter, submission.tokens, submission.fingerprints);
  }

  return submission;
}

std::string read_source_snippet(const std::filesystem::path& path,
                                const NormalizedToken& first,
                                const NormalizedToken& last) {
  std::ifstream input(path);
  if (!input) {
    return "[source unavailable]\n";
  }

  const unsigned begin_line = first.line > 2 ? first.line - 2 : 1;
  const unsigned end_line = last.line + 2;

  std::vector<std::string> lines;
  std::string line;
  unsigned line_no = 0;

  while (std::getline(input, line)) {
    ++line_no;
    if (line_no < begin_line || line_no > end_line) {
      continue;
    }
    if (lines.size() == 8) {
      lines.push_back("...");
      break;
    }
    lines.push_back(std::to_string(line_no) + ": " + line);
  }

  std::ostringstream out;
  for (const auto& entry : lines) {
    out << entry << '\n';
  }
  return out.str();
}

void validate_output_directory(const std::filesystem::path& output) {
  if (output.empty()) {
    throw std::invalid_argument("output directory is required");
  }

  std::error_code ec;
  const auto status = std::filesystem::symlink_status(output, ec);
  if (ec && ec != std::errc::no_such_file_or_directory) {
    throw std::runtime_error("cannot inspect output directory");
  }
  ec.clear();

  if (std::filesystem::is_symlink(status)) {
    throw std::invalid_argument("output path must not be a symlink");
  }
  if (!std::filesystem::exists(status)) {
    return;
  }
  if (!std::filesystem::is_directory(status)) {
    throw std::invalid_argument("output path is not a directory");
  }
  if (std::filesystem::directory_iterator(output) != std::filesystem::directory_iterator{}) {
    throw std::invalid_argument("output directory must be absent or empty");
  }
}

void write_comparisons_csv(const std::filesystem::path& csv_path,
                           const std::vector<Submission>& submissions,
                           const std::vector<PairResult>& reported) {
  std::ofstream out(csv_path);
  if (!out) {
    throw std::runtime_error("cannot write comparisons.csv");
  }

  out << "submission_a,path_a,submission_b,path_b,comparison_type,"
      << "matching_regions,longest_region_tokens,approx_chains,gap_tokens,"
      << "coverage_a,coverage_b,similarity,containment_a,containment_b,max_containment\n"
      << std::fixed << std::setprecision(6);

  for (const auto& result : reported) {
    const auto& sub_a = submissions[result.index_a];
    const auto& sub_b = submissions[result.index_b];
    out << csv_escape(sub_a.id) << ','
        << csv_escape(sub_a.path.string()) << ','
        << csv_escape(sub_b.id) << ','
        << csv_escape(sub_b.path.string()) << ','
        << comparison_type_name(result.type) << ','
        << result.metrics.regions.size() << ','
        << result.metrics.longest_region << ','
        << result.metrics.approx_chains << ','
        << result.metrics.gap_tokens << ','
        << result.metrics.coverage_a << ','
        << result.metrics.coverage_b << ','
        << result.metrics.similarity << ',' << result.metrics.containment_a << ','
        << result.metrics.containment_b << ',' << result.metrics.max_containment << '\n';
  }

  if (!out) {
    throw std::runtime_error("failed writing comparisons.csv");
  }
}

void write_match_reports(const std::filesystem::path& matches_dir,
                         const std::vector<Submission>& submissions,
                         const std::vector<PairResult>& reported) {
  std::filesystem::create_directory(matches_dir);
  std::unordered_set<std::string> used_names;

  for (const auto& result : reported) {
    const auto& sub_a = submissions[result.index_a];
    const auto& sub_b = submissions[result.index_b];
    const std::string filename = pair_report_filename(sub_a.id, sub_b.id);

    if (!used_names.insert(filename).second) {
      throw std::runtime_error("pair report filename collision");
    }

    std::ofstream out(matches_dir / filename);
    if (!out) {
      throw std::runtime_error("cannot write match report");
    }

    out << "Submission A: " << sub_a.id << '\n'
        << "Path A: " << sub_a.path.string() << '\n'
        << "Submission B: " << sub_b.id << '\n'
        << "Path B: " << sub_b.path.string() << '\n'
        << "Comparison: " << comparison_type_name(result.type) << '\n'
        << "Regions: " << result.metrics.regions.size() << '\n'
        << "Longest region: " << result.metrics.longest_region << " tokens\n"
        << "Approx chains: " << result.metrics.approx_chains << '\n'
        << "Gap tokens bridged: " << result.metrics.gap_tokens << '\n'
        << "Excluded starter tokens A: " << result.metrics.excluded_tokens_a << '\n'
        << "Excluded starter tokens B: " << result.metrics.excluded_tokens_b << '\n'
        << std::fixed << std::setprecision(6)
        << "Coverage A: " << result.metrics.coverage_a << '\n'
        << "Coverage B: " << result.metrics.coverage_b << '\n'
        << "Similarity: " << result.metrics.similarity << '\n'
        << "Containment A: " << result.metrics.containment_a << '\n'
        << "Containment B: " << result.metrics.containment_b << '\n'
        << "Max containment: " << result.metrics.max_containment << '\n';
    if (result.metrics.hot_kgrams_skipped > 0) {
      out << "Hot k-grams skipped: " << result.metrics.hot_kgrams_skipped << '\n';
    }

    for (const auto& region : result.metrics.regions) {
      const auto& first_a = sub_a.tokens[region.start_a];
      const auto& last_a = sub_a.tokens[region.end_a - 1];
      const auto& first_b = sub_b.tokens[region.start_b];
      const auto& last_b = sub_b.tokens[region.end_b - 1];

      out << "\nTokens A [" << region.start_a << ", " << region.end_a << ") lines "
          << first_a.line << ':' << first_a.column << '-'
          << last_a.line << ':' << last_a.column << '\n'
          << read_source_snippet(sub_a.path, first_a, last_a);

      out << "Tokens B [" << region.start_b << ", " << region.end_b << ") lines "
          << first_b.line << ':' << first_b.column << '-'
          << last_b.line << ':' << last_b.column << '\n'
          << read_source_snippet(sub_b.path, first_b, last_b);
    }

    if (!out) {
      throw std::runtime_error("failed writing match report");
    }
  }
}

void write_summary_txt(const std::filesystem::path& summary_path,
                       const AnalysisSummary& summary,
                       const std::vector<Submission>& submissions,
                       const std::vector<PairResult>& top_pairs) {
  std::ofstream out(summary_path);
  if (!out) {
    throw std::runtime_error("cannot write summary.txt");
  }

  out << "Current discovered: " << summary.current_discovered << '\n'
      << "Historical discovered: " << summary.historical_discovered << '\n'
      << "Current valid: " << summary.current_valid << '\n'
      << "Historical valid: " << summary.historical_valid << '\n'
      << "Starter files loaded: " << summary.starter_files_loaded << '\n'
      << "Skipped or failed: " << summary.skipped_or_failed << '\n'
      << "Pairs compared: " << summary.pairs_compared << '\n'
      << "Pairs reported: " << summary.pairs_reported << '\n'
      << "Normalization: " << to_string(summary.normalization) << '\n'
      << "Match mode: " << to_string(summary.match_mode) << '\n'
      << "K-gram size: " << summary.kgram_size << '\n'
      << "Max gap: " << summary.max_gap << '\n'
      << "Threshold: " << std::fixed << std::setprecision(6) << summary.threshold << '\n'
      << "\nHighest-scoring pairs:\n";

  for (const auto& result : top_pairs) {
    out << submissions[result.index_a].id << " | "
        << submissions[result.index_b].id << " | "
        << std::fixed << std::setprecision(6) << result.metrics.similarity << '\n';
  }

  out << "\nSimilarity is evidence for human review, not proof of plagiarism. "
      << "Starter and template code can create common matches unless excluded with --starter.\n";

  if (!out) {
    throw std::runtime_error("failed writing summary.txt");
  }
}

}  // namespace

std::string csv_escape(std::string_view value) {
  std::string neutralized;
  if (!value.empty() &&
      (value[0] == '=' || value[0] == '+' || value[0] == '-' ||
       value[0] == '@' || value[0] == '\t' || value[0] == '\r')) {
    neutralized.reserve(value.size() + 1);
    neutralized.push_back('\'');
    neutralized.append(value);
    value = neutralized;
  }

  if (value.find_first_of(",\"\n\r") == std::string_view::npos) {
    return std::string(value);
  }

  std::string quoted = "\"";
  for (char ch : value) {
    if (ch == '"') {
      quoted.push_back('"');
    }
    quoted.push_back(ch);
  }
  quoted.push_back('"');
  return quoted;
}

std::string pair_report_filename(std::string_view id_a, std::string_view id_b) {
  std::string joined(id_a);
  joined.push_back('\0');
  joined.append(id_b);

  std::uint64_t hash = 14695981039346656037ULL;
  for (unsigned char byte : joined) {
    hash ^= byte;
    hash *= 1099511628211ULL;
  }

  return sanitize_id(id_a) + "__" + sanitize_id(id_b) + "__" + format_hex64(hash) + ".txt";
}

AnalysisSummary run_analysis(const AnalysisOptions& options) {
  const auto total_start = Clock::now();

  if (options.kgram_size == 0) {
    throw std::invalid_argument("k-gram size must be at least 1");
  }
  if (!std::isfinite(options.threshold) || options.threshold < 0.0 || options.threshold > 1.0) {
    throw std::invalid_argument("threshold must be between 0 and 1");
  }
  if (options.containment_threshold &&
      (!std::isfinite(*options.containment_threshold) ||
       *options.containment_threshold < 0.0 ||
       *options.containment_threshold > 1.0)) {
    throw std::invalid_argument("containment threshold must be between 0 and 1");
  }

  std::error_code ec;
  if (!std::filesystem::is_directory(options.current_dir, ec) || ec) {
    throw std::invalid_argument("current directory is not a directory");
  }
  if (options.historical_dir && (!std::filesystem::is_directory(*options.historical_dir, ec) || ec)) {
    throw std::invalid_argument("historical directory is not a directory");
  }

  auto output = options.output_dir.lexically_normal();
  if (!output.has_filename() && output != output.root_path()) {
    output = output.parent_path();
  }
  validate_output_directory(output);

  AnalysisSummary summary;
  summary.kgram_size = options.kgram_size;
  summary.max_gap = options.max_gap;
  summary.threshold = options.threshold;
  summary.containment_threshold = options.containment_threshold;
  summary.normalization = options.normalization;
  summary.match_mode = options.match_mode;
  summary.output_dir = output;

  const auto current_files = discover_cpp_files(
      options.current_dir, summary.errors, summary.current_discovered, summary.skipped_or_failed);

  std::vector<std::filesystem::path> historical_files;
  if (options.historical_dir) {
    historical_files = discover_cpp_files(
        *options.historical_dir, summary.errors, summary.historical_discovered, summary.skipped_or_failed);
  }

  std::unordered_set<std::string> seen_ids;
  std::vector<std::pair<std::filesystem::path, bool>> input_entries;

  auto register_entries = [&](const std::vector<std::filesystem::path>& files, bool is_historical) {
    const std::string prefix = is_historical ? "h:" : "c:";
    for (const auto& path : files) {
      const std::string id = path.filename().string();
      if (!seen_ids.insert(prefix + id).second) {
        summary.errors.push_back(id + ": duplicate submission ID");
        ++summary.skipped_or_failed;
        continue;
      }
      input_entries.emplace_back(path, is_historical);
    }
  };

  register_entries(current_files, false);
  register_entries(historical_files, true);

  const unsigned hardware_threads = std::thread::hardware_concurrency();
  const std::size_t requested_threads = options.threads > 0
      ? options.threads
      : std::max<std::size_t>(1, std::min<std::size_t>(hardware_threads ? hardware_threads : 1, 8));
  summary.threads_used = std::max<std::size_t>(
      1, std::min<std::size_t>(requested_threads, input_entries.size()));

  const auto preprocess_start = Clock::now();

  // Load and validate instructor starter files sequentially first (also warms up libclang).
  StarterFilter starter_filter;
  const StarterFilter* starter_ptr = nullptr;
  if (!options.starter_files.empty()) {
    std::vector<std::vector<NormalizedToken>> starter_docs;
    starter_docs.reserve(options.starter_files.size());
    std::unordered_set<std::string> seen_starters;
    for (const auto& starter_path : options.starter_files) {
      std::error_code canonical_ec;
      auto canonical = std::filesystem::weakly_canonical(starter_path, canonical_ec);
      if (canonical_ec) {
        canonical = std::filesystem::absolute(starter_path, canonical_ec);
      }
      if (!seen_starters.insert(canonical.string()).second) {
        continue;
      }

      const auto tokenized = tokenize_file(starter_path);
      if (!tokenized.ok) {
        throw std::invalid_argument("cannot tokenize starter file " + starter_path.string() + ": " + tokenized.error);
      }
      if (!tokenized.is_empty) {
        starter_docs.push_back(normalize_tokens(tokenized.tokens, options.normalization));
        ++summary.starter_files_loaded;
      }
    }
    starter_filter = build_starter_filter(std::move(starter_docs), options.kgram_size);
    starter_ptr = &starter_filter;
  }

  std::vector<Submission> submissions;
  submissions.reserve(input_entries.size());

  std::size_t next_index = 0;
  // Warm up libclang once on the main thread if no starter file already did so.
  if (summary.threads_used > 1 && input_entries.size() > 1 && !starter_ptr) {
    try {
      submissions.push_back(preprocess_submission(
          input_entries[0].first, input_entries[0].second, options.kgram_size, options.normalization, starter_ptr));
    } catch (const std::exception& err) {
      summary.errors.push_back(input_entries[0].first.filename().string() + ": " + err.what());
      ++summary.skipped_or_failed;
    }
    next_index = 1;
  }

  const std::size_t remaining = input_entries.size() - next_index;
  const std::size_t preprocess_workers = std::min<std::size_t>(summary.threads_used, remaining);

  if (preprocess_workers <= 1) {
    for (std::size_t i = next_index; i < input_entries.size(); ++i) {
      try {
        submissions.push_back(preprocess_submission(
            input_entries[i].first, input_entries[i].second, options.kgram_size, options.normalization, starter_ptr));
      } catch (const std::exception& err) {
        summary.errors.push_back(input_entries[i].first.filename().string() + ": " + err.what());
        ++summary.skipped_or_failed;
      }
    }
  } else {
    ThreadPool pool(preprocess_workers);
    std::vector<std::future<Submission>> futures;
    futures.reserve(remaining);

    for (std::size_t i = next_index; i < input_entries.size(); ++i) {
      futures.push_back(pool.submit([path = input_entries[i].first,
                                     hist = input_entries[i].second,
                                     k = options.kgram_size,
                                     norm = options.normalization,
                                     starter_ptr] {
        return preprocess_submission(path, hist, k, norm, starter_ptr);
      }));
    }

    for (std::size_t j = 0; j < futures.size(); ++j) {
      try {
        submissions.push_back(futures[j].get());
      } catch (const std::exception& err) {
        summary.errors.push_back(input_entries[next_index + j].first.filename().string() + ": " + err.what());
        ++summary.skipped_or_failed;
      }
    }
  }

  summary.preprocess_ms = std::chrono::duration<double, std::milli>(Clock::now() - preprocess_start).count();

  std::sort(submissions.begin(), submissions.end(), [](const Submission& lhs, const Submission& rhs) {
    return std::tie(lhs.historical, lhs.id) < std::tie(rhs.historical, rhs.id);
  });

  for (const auto& submission : submissions) {
    summary.errors.insert(summary.errors.end(), submission.warnings.begin(), submission.warnings.end());
    if (submission.historical) {
      ++summary.historical_valid;
    } else {
      ++summary.current_valid;
    }
  }

  // Memory-bounded pairwise scheduling: O(threads) futures/tasks and O(reported + top-K) results.
  const auto compare_start = Clock::now();
  const std::size_t total_subs = submissions.size();
  const std::size_t worker_count = std::min<std::size_t>(summary.threads_used, total_subs);

  struct WorkerOutput {
    std::size_t pairs_compared = 0;
    std::vector<PairResult> reported;
    std::vector<PairResult> top_pairs;
  };

  std::atomic<std::size_t> next_row{0};
  auto run_worker = [&]() -> WorkerOutput {
    WorkerOutput local;

    for (;;) {
      const std::size_t i = next_row.fetch_add(1, std::memory_order_relaxed);
      if (i >= total_subs) {
        break;
      }
      if (submissions[i].historical) {
        continue;
      }

      const auto& sub_a = submissions[i];
      const auto* mask_a = sub_a.starter_mask.empty() ? nullptr : &sub_a.starter_mask;

      for (std::size_t j = i + 1; j < total_subs; ++j) {
        const auto& sub_b = submissions[j];
        const auto* mask_b = sub_b.starter_mask.empty() ? nullptr : &sub_b.starter_mask;
        const auto type = sub_b.historical ? ComparisonType::CurrentHistorical : ComparisonType::CurrentCurrent;

        PairMetrics metrics = options.match_mode == MatchMode::Exact
            ? compare_fingerprinted(sub_a.tokens, sub_b.tokens,
                                    sub_a.fingerprints, sub_b.fingerprints,
                                    options.kgram_size, options.normalization,
                                    mask_a, mask_b)
            : compare_approximate(sub_a.tokens, sub_b.tokens,
                                  sub_a.anchor_fingerprints, sub_b.anchor_fingerprints,
                                  options.kgram_size, options.max_gap,
                                  options.normalization, mask_a, mask_b);

        ++local.pairs_compared;
        PairResult pair{i, j, type, std::move(metrics)};

        const bool passes_similarity = pair.metrics.similarity >= options.threshold;
        const bool passes_containment =
            options.containment_threshold.has_value() &&
            pair.metrics.max_containment >= *options.containment_threshold;
        if (!pair.metrics.regions.empty() && (passes_similarity || passes_containment)) {
          local.reported.push_back(pair);
        }
        keep_top_pair(local.top_pairs, pair, submissions);
      }
    }

    return local;
  };

  std::vector<PairResult> reported;
  std::vector<PairResult> top_pairs;

  if (worker_count <= 1) {
    auto local = run_worker();
    summary.pairs_compared = local.pairs_compared;
    reported = std::move(local.reported);
    top_pairs = std::move(local.top_pairs);
  } else {
    ThreadPool pool(worker_count);
    std::vector<std::future<WorkerOutput>> futures;
    futures.reserve(worker_count);

    for (std::size_t w = 0; w < worker_count; ++w) {
      futures.push_back(pool.submit(run_worker));
    }

    for (auto& future : futures) {
      auto local = future.get();
      summary.pairs_compared += local.pairs_compared;
      reported.insert(reported.end(),
                      std::make_move_iterator(local.reported.begin()),
                      std::make_move_iterator(local.reported.end()));
      for (const auto& candidate : local.top_pairs) {
        keep_top_pair(top_pairs, candidate, submissions);
      }
    }
  }

  summary.compare_ms = std::chrono::duration<double, std::milli>(Clock::now() - compare_start).count();

  std::sort(reported.begin(), reported.end(), [&](const PairResult& lhs, const PairResult& rhs) {
    return pair_comes_before(lhs, rhs, submissions);
  });
  summary.pairs_reported = reported.size();
  std::sort(summary.errors.begin(), summary.errors.end());

  auto parent = output.parent_path();
  if (parent.empty()) {
    parent = ".";
  }
  std::filesystem::create_directories(parent);

  std::string temp_template = (parent / ".mila-tmp-XXXXXX").string();
  if (!mkdtemp(temp_template.data())) {
    throw std::runtime_error("cannot create temporary output directory");
  }

  TempDirGuard temp_guard{temp_template};
  const std::filesystem::path staging_dir(temp_template);

  write_comparisons_csv(staging_dir / "comparisons.csv", submissions, reported);
  write_match_reports(staging_dir / "matches", submissions, reported);
  write_summary_txt(staging_dir / "summary.txt", summary, submissions, top_pairs);

  if (!summary.errors.empty()) {
    std::ofstream errors_out(staging_dir / "errors.txt");
    if (!errors_out) {
      throw std::runtime_error("cannot write errors.txt");
    }
    for (const auto& line : summary.errors) {
      errors_out << line << '\n';
    }
    if (!errors_out) {
      throw std::runtime_error("failed writing errors.txt");
    }
  }

  std::filesystem::rename(staging_dir, output);
  temp_guard.committed = true;

  summary.total_ms = std::chrono::duration<double, std::milli>(Clock::now() - total_start).count();
  return summary;
}

}  // namespace mila
