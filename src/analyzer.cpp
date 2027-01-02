#include "mila/analyzer.hpp"

#include "mila/thread_pool.hpp"
#include "mila/tokenizer.hpp"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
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

std::string sanitize_id(std::string_view input) {
  std::string out;
  out.reserve(std::min<std::size_t>(input.size(), 80));
  for (unsigned char ch : input) {
    if (out.size() == 80) break;
    const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                    (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
    out.push_back(ok ? static_cast<char>(ch) : '_');
  }
  return out.empty() ? "submission" : out;
}

bool pair_before(const PairResult& l, const PairResult& r, const std::vector<Submission>& subs) {
  if (l.metrics.similarity != r.metrics.similarity) return l.metrics.similarity > r.metrics.similarity;
  return std::tie(subs[l.index_a].id, subs[l.index_b].id, l.type) <
         std::tie(subs[r.index_a].id, subs[r.index_b].id, r.type);
}

void keep_top_pair(std::vector<PairResult>& top, const PairResult& cand, const std::vector<Submission>& subs) {
  if (top.size() < kTopPairsLimit) {
    top.push_back(cand);
  } else if (pair_before(cand, top.back(), subs)) {
    top.back() = cand;
  } else {
    return;
  }
  std::sort(top.begin(), top.end(),
            [&](const PairResult& a, const PairResult& b) { return pair_before(a, b, subs); });
}

void check_threshold(double value, const char* name) {
  if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
    throw std::invalid_argument(std::string(name) + " must be between 0 and 1");
  }
}

std::vector<std::filesystem::path> discover_cpp_files(const std::filesystem::path& dir,
                                                      std::vector<std::string>& errors,
                                                      std::size_t& discovered,
                                                      std::size_t& skipped) {
  std::vector<std::filesystem::path> files;
  std::error_code ec;
  for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const auto entry = it->path();
    const std::string name = entry.filename().string();
    std::error_code eec;
    const bool is_dir = it->is_directory(eec);
    const bool is_file = !eec && !is_dir && it->is_regular_file(eec);
    if (eec) {
      errors.push_back(name + ": cannot inspect entry (" + eec.message() + ")");
      ++skipped;
    } else if (is_dir) {
      continue;
    } else if (!is_file) {
      errors.push_back(name + ": skipped non-regular file");
      ++skipped;
    } else if (entry.extension() == ".cpp") {
      files.push_back(entry);
    } else {
      errors.push_back(name + ": skipped non-.cpp file");
      ++skipped;
    }
  }
  if (ec) throw std::runtime_error("cannot read input directory: " + dir.string());
  std::sort(files.begin(), files.end(),
            [](const auto& l, const auto& r) { return l.filename().string() < r.filename().string(); });
  discovered = files.size();
  return files;
}

Submission preprocess_submission(std::filesystem::path path,
                                 bool historical,
                                 std::size_t kgram_size,
                                 NormalizationMode normalization,
                                 const StarterFilter* starter) {
  Submission sub{path.filename().string(), std::move(path), historical, {}, {}, {}, {}, {}};
  const auto tok = tokenize_file(sub.path);
  if (!tok.ok) throw std::runtime_error(tok.error);
  if (tok.is_empty) throw std::runtime_error("empty file");
  for (const auto& d : tok.diagnostics) {
    if (d.severity == Diagnostic::Severity::Warning) sub.warnings.push_back(sub.id + ": " + d.message);
  }
  sub.tokens = normalize_tokens(tok.tokens, normalization);
  sub.fingerprints = build_fingerprints(sub.tokens, kgram_size);
  const auto anchor_k = kgram_size >= 6 ? std::max<std::size_t>(4, kgram_size / 2) : kgram_size;
  sub.anchor_fingerprints = build_fingerprints(sub.tokens, anchor_k);
  if (starter && !starter->index.empty()) {
    sub.starter_mask = build_starter_mask(*starter, sub.tokens, sub.fingerprints);
  }
  return sub;
}

std::string read_snippet(const std::filesystem::path& path,
                         const NormalizedToken& first,
                         const NormalizedToken& last) {
  std::ifstream in(path);
  if (!in) return "[source unavailable]\n";
  const unsigned begin = first.line > 2 ? first.line - 2 : 1;
  const unsigned end = last.line + 2;
  std::ostringstream out;
  std::string line;
  unsigned ln = 0, count = 0;
  while (std::getline(in, line)) {
    if (++ln < begin || ln > end) continue;
    if (count == 8) {
      out << "...\n";
      break;
    }
    out << ln << ": " << line << '\n';
    ++count;
  }
  return out.str();
}

void validate_output_dir(const std::filesystem::path& output) {
  if (output.empty()) throw std::invalid_argument("output directory is required");
  std::error_code ec;
  const auto st = std::filesystem::symlink_status(output, ec);
  if (ec && ec != std::errc::no_such_file_or_directory) throw std::runtime_error("cannot inspect output directory");
  if (std::filesystem::is_symlink(st)) throw std::invalid_argument("output path must not be a symlink");
  if (!std::filesystem::exists(st)) return;
  if (!std::filesystem::is_directory(st)) throw std::invalid_argument("output path is not a directory");
  if (std::filesystem::directory_iterator(output) != std::filesystem::directory_iterator{}) {
    throw std::invalid_argument("output directory must be absent or empty");
  }
}

void write_reports(const std::filesystem::path& staging,
                   const AnalysisSummary& summary,
                   const std::vector<Submission>& subs,
                   const std::vector<PairResult>& reported,
                   const std::vector<PairResult>& top) {
  // comparisons.csv
  {
    std::ofstream out(staging / "comparisons.csv");
    if (!out) throw std::runtime_error("cannot write comparisons.csv");
    out << "submission_a,path_a,submission_b,path_b,comparison_type,"
        << "matching_regions,longest_region_tokens,approx_chains,gap_tokens,"
        << "coverage_a,coverage_b,similarity,containment_a,containment_b,max_containment\n"
        << std::fixed << std::setprecision(6);
    for (const auto& r : reported) {
      const auto& a = subs[r.index_a];
      const auto& b = subs[r.index_b];
      const auto& m = r.metrics;
      out << csv_escape(a.id) << ',' << csv_escape(a.path.string()) << ','
          << csv_escape(b.id) << ',' << csv_escape(b.path.string()) << ','
          << comparison_type_name(r.type) << ',' << m.regions.size() << ','
          << m.longest_region << ',' << m.approx_chains << ',' << m.gap_tokens << ','
          << m.coverage_a << ',' << m.coverage_b << ',' << m.similarity << ','
          << m.containment_a << ',' << m.containment_b << ',' << m.max_containment << '\n';
    }
    if (!out) throw std::runtime_error("failed writing comparisons.csv");
  }

  // matches/*.txt
  const auto matches_dir = staging / "matches";
  std::filesystem::create_directory(matches_dir);
  std::unordered_set<std::string> used_names;
  for (const auto& r : reported) {
    const auto& a = subs[r.index_a];
    const auto& b = subs[r.index_b];
    const auto& m = r.metrics;
    const std::string fname = pair_report_filename(a.id, b.id);
    if (!used_names.insert(fname).second) throw std::runtime_error("pair report filename collision");
    std::ofstream out(matches_dir / fname);
    if (!out) throw std::runtime_error("cannot write match report");
    out << "Submission A: " << a.id << "\nPath A: " << a.path.string()
        << "\nSubmission B: " << b.id << "\nPath B: " << b.path.string()
        << "\nComparison: " << comparison_type_name(r.type)
        << "\nRegions: " << m.regions.size()
        << "\nLongest region: " << m.longest_region << " tokens"
        << "\nApprox chains: " << m.approx_chains
        << "\nGap tokens bridged: " << m.gap_tokens
        << "\nExcluded starter tokens A: " << m.excluded_tokens_a
        << "\nExcluded starter tokens B: " << m.excluded_tokens_b
        << std::fixed << std::setprecision(6)
        << "\nCoverage A: " << m.coverage_a << "\nCoverage B: " << m.coverage_b
        << "\nSimilarity: " << m.similarity
        << "\nContainment A: " << m.containment_a << "\nContainment B: " << m.containment_b
        << "\nMax containment: " << m.max_containment << '\n';
    if (m.hot_kgrams_skipped > 0) out << "Hot k-grams skipped: " << m.hot_kgrams_skipped << '\n';
    for (const auto& reg : m.regions) {
      const auto &fa = a.tokens[reg.start_a], &la = a.tokens[reg.end_a - 1];
      const auto &fb = b.tokens[reg.start_b], &lb = b.tokens[reg.end_b - 1];
      out << "\nTokens A [" << reg.start_a << ", " << reg.end_a << ") lines "
          << fa.line << ':' << fa.column << '-' << la.line << ':' << la.column << '\n'
          << read_snippet(a.path, fa, la)
          << "Tokens B [" << reg.start_b << ", " << reg.end_b << ") lines "
          << fb.line << ':' << fb.column << '-' << lb.line << ':' << lb.column << '\n'
          << read_snippet(b.path, fb, lb);
    }
    if (!out) throw std::runtime_error("failed writing match report");
  }

  // summary.txt
  {
    std::ofstream out(staging / "summary.txt");
    if (!out) throw std::runtime_error("cannot write summary.txt");
    out << "Current discovered: " << summary.current_discovered
        << "\nHistorical discovered: " << summary.historical_discovered
        << "\nCurrent valid: " << summary.current_valid
        << "\nHistorical valid: " << summary.historical_valid
        << "\nStarter files loaded: " << summary.starter_files_loaded
        << "\nSkipped or failed: " << summary.skipped_or_failed
        << "\nPairs compared: " << summary.pairs_compared
        << "\nPairs reported: " << summary.pairs_reported
        << "\nNormalization: " << to_string(summary.normalization)
        << "\nMatch mode: " << to_string(summary.match_mode)
        << "\nK-gram size: " << summary.kgram_size
        << "\nMax gap: " << summary.max_gap
        << "\nThreshold: " << std::fixed << std::setprecision(6) << summary.threshold
        << "\n\nHighest-scoring pairs:\n";
    for (const auto& r : top) {
      out << subs[r.index_a].id << " | " << subs[r.index_b].id << " | "
          << std::fixed << std::setprecision(6) << r.metrics.similarity << '\n';
    }
    out << "\nSimilarity is evidence for human review, not proof of plagiarism. "
        << "Starter and template code can create common matches unless excluded with --starter.\n";
    if (!out) throw std::runtime_error("failed writing summary.txt");
  }

  // errors.txt (only when warnings or errors exist)
  if (!summary.errors.empty()) {
    std::ofstream out(staging / "errors.txt");
    if (!out) throw std::runtime_error("cannot write errors.txt");
    for (const auto& line : summary.errors) out << line << '\n';
    if (!out) throw std::runtime_error("failed writing errors.txt");
  }
}

}  // namespace

std::string csv_escape(std::string_view value) {
  std::string neutralized;
  if (!value.empty() && std::string_view("=+-@\t\r").find(value[0]) != std::string_view::npos) {
    neutralized.reserve(value.size() + 1);
    neutralized.push_back('\'');
    neutralized.append(value);
    value = neutralized;
  }
  if (value.find_first_of(",\"\n\r") == std::string_view::npos) return std::string(value);

  std::string quoted = "\"";
  for (char ch : value) {
    if (ch == '"') quoted.push_back('"');
    quoted.push_back(ch);
  }
  quoted.push_back('"');
  return quoted;
}

std::string pair_report_filename(std::string_view id_a, std::string_view id_b) {
  std::uint64_t hash = 14695981039346656037ULL;
  auto feed = [&hash](unsigned char byte) { hash = (hash ^ byte) * 1099511628211ULL; };
  for (unsigned char ch : id_a) feed(ch);
  feed('\0');
  for (unsigned char ch : id_b) feed(ch);
  char hex[17]{};
  std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(hash));
  return sanitize_id(id_a) + "__" + sanitize_id(id_b) + "__" + hex + ".txt";
}

AnalysisSummary run_analysis(const AnalysisOptions& options) {
  const auto total_start = Clock::now();
  if (options.kgram_size == 0) throw std::invalid_argument("k-gram size must be at least 1");
  check_threshold(options.threshold, "threshold");
  if (options.containment_threshold) check_threshold(*options.containment_threshold, "containment threshold");

  std::error_code ec;
  if (!std::filesystem::is_directory(options.current_dir, ec) || ec) {
    throw std::invalid_argument("current directory is not a directory");
  }
  if (options.historical_dir && (!std::filesystem::is_directory(*options.historical_dir, ec) || ec)) {
    throw std::invalid_argument("historical directory is not a directory");
  }

  auto output = options.output_dir.lexically_normal();
  if (!output.has_filename() && output != output.root_path()) output = output.parent_path();
  validate_output_dir(output);

  AnalysisSummary summary;
  summary.kgram_size = options.kgram_size;
  summary.max_gap = options.max_gap;
  summary.threshold = options.threshold;
  summary.containment_threshold = options.containment_threshold;
  summary.normalization = options.normalization;
  summary.match_mode = options.match_mode;
  summary.output_dir = output;

  std::vector<std::pair<std::filesystem::path, bool>> entries;
  std::unordered_set<std::string> seen_ids;
  auto add_dir = [&](const std::filesystem::path& dir, bool hist, std::size_t& count) {
    const std::string prefix = hist ? "h:" : "c:";
    for (const auto& p : discover_cpp_files(dir, summary.errors, count, summary.skipped_or_failed)) {
      const std::string id = p.filename().string();
      if (!seen_ids.insert(prefix + id).second) {
        summary.errors.push_back(id + ": duplicate submission ID");
        ++summary.skipped_or_failed;
        continue;
      }
      entries.emplace_back(p, hist);
    }
  };
  add_dir(options.current_dir, false, summary.current_discovered);
  if (options.historical_dir) add_dir(*options.historical_dir, true, summary.historical_discovered);

  const unsigned hw = std::thread::hardware_concurrency();
  const std::size_t requested = options.threads > 0 ? options.threads : std::clamp<std::size_t>(hw ? hw : 1, 1, 8);
  summary.threads_used = std::max<std::size_t>(1, std::min<std::size_t>(requested, entries.size()));

  const auto preprocess_start = Clock::now();
  StarterFilter starter_filter;
  const StarterFilter* starter_ptr = nullptr;
  if (!options.starter_files.empty()) {
    std::vector<std::vector<NormalizedToken>> starter_docs;
    std::unordered_set<std::string> seen_starters;
    for (const auto& path : options.starter_files) {
      std::error_code cec;
      auto canon = std::filesystem::weakly_canonical(path, cec);
      if (cec) canon = std::filesystem::absolute(path, cec);
      if (!seen_starters.insert(canon.string()).second) continue;
      const auto tok = tokenize_file(path);
      if (!tok.ok) throw std::invalid_argument("cannot tokenize starter file " + path.string() + ": " + tok.error);
      if (!tok.is_empty) {
        starter_docs.push_back(normalize_tokens(tok.tokens, options.normalization));
        ++summary.starter_files_loaded;
      }
    }
    starter_filter = build_starter_filter(std::move(starter_docs), options.kgram_size);
    starter_ptr = &starter_filter;
  }

  std::vector<Submission> subs;
  subs.reserve(entries.size());
  auto record_one = [&](std::size_t idx, auto&& fn) {
    try {
      subs.push_back(fn());
    } catch (const std::exception& err) {
      summary.errors.push_back(entries[idx].first.filename().string() + ": " + err.what());
      ++summary.skipped_or_failed;
    }
  };

  std::size_t next_idx = 0;
  // Warm up libclang once on the main thread if no starter file already did.
  if (summary.threads_used > 1 && entries.size() > 1 && !starter_ptr) {
    record_one(0, [&] {
      return preprocess_submission(entries[0].first, entries[0].second, options.kgram_size,
                                   options.normalization, starter_ptr);
    });
    next_idx = 1;
  }

  const std::size_t remaining = entries.size() - next_idx;
  const std::size_t pre_workers = std::min<std::size_t>(summary.threads_used, remaining);
  if (pre_workers <= 1) {
    for (std::size_t i = next_idx; i < entries.size(); ++i) {
      record_one(i, [&] {
        return preprocess_submission(entries[i].first, entries[i].second, options.kgram_size,
                                     options.normalization, starter_ptr);
      });
    }
  } else {
    ThreadPool pool(pre_workers);
    std::vector<std::future<Submission>> futures;
    futures.reserve(remaining);
    for (std::size_t i = next_idx; i < entries.size(); ++i) {
      futures.push_back(pool.submit([p = entries[i].first, h = entries[i].second,
                                     k = options.kgram_size, n = options.normalization, starter_ptr] {
        return preprocess_submission(p, h, k, n, starter_ptr);
      }));
    }
    for (std::size_t j = 0; j < futures.size(); ++j) {
      record_one(next_idx + j, [&] { return futures[j].get(); });
    }
  }
  summary.preprocess_ms = std::chrono::duration<double, std::milli>(Clock::now() - preprocess_start).count();

  std::sort(subs.begin(), subs.end(), [](const Submission& l, const Submission& r) {
    return std::tie(l.historical, l.id) < std::tie(r.historical, r.id);
  });
  for (const auto& s : subs) {
    summary.errors.insert(summary.errors.end(), s.warnings.begin(), s.warnings.end());
    ++(s.historical ? summary.historical_valid : summary.current_valid);
  }

  // Memory-bounded pairwise scheduling: O(threads) futures and O(reported + top-K) results.
  const auto compare_start = Clock::now();
  const std::size_t worker_count = std::min<std::size_t>(summary.threads_used, subs.size());
  struct WorkerOutput {
    std::size_t pairs_compared = 0;
    std::vector<PairResult> reported;
    std::vector<PairResult> top;
  };
  std::atomic<std::size_t> next_row{0};
  auto run_worker = [&]() -> WorkerOutput {
    WorkerOutput local;
    for (;;) {
      const std::size_t i = next_row.fetch_add(1, std::memory_order_relaxed);
      if (i >= subs.size()) break;
      if (subs[i].historical) continue;
      const auto& a = subs[i];
      const auto* mask_a = a.starter_mask.empty() ? nullptr : &a.starter_mask;
      for (std::size_t j = i + 1; j < subs.size(); ++j) {
        const auto& b = subs[j];
        const auto* mask_b = b.starter_mask.empty() ? nullptr : &b.starter_mask;
        auto m = options.match_mode == MatchMode::Exact
                     ? compare_fingerprinted(a.tokens, b.tokens, a.fingerprints, b.fingerprints,
                                             options.kgram_size, options.normalization, mask_a, mask_b)
                     : compare_approximate(a.tokens, b.tokens, a.anchor_fingerprints, b.anchor_fingerprints,
                                           options.kgram_size, options.max_gap, options.normalization,
                                           mask_a, mask_b);
        ++local.pairs_compared;
        PairResult pair{i, j, b.historical ? ComparisonType::CurrentHistorical : ComparisonType::CurrentCurrent,
                        std::move(m)};
        const bool pass = pair.metrics.similarity >= options.threshold ||
                          (options.containment_threshold &&
                           pair.metrics.max_containment >= *options.containment_threshold);
        if (!pair.metrics.regions.empty() && pass) local.reported.push_back(pair);
        keep_top_pair(local.top, pair, subs);
      }
    }
    return local;
  };

  std::vector<PairResult> reported, top_pairs;
  if (worker_count <= 1) {
    auto local = run_worker();
    summary.pairs_compared = local.pairs_compared;
    reported = std::move(local.reported);
    top_pairs = std::move(local.top);
  } else {
    ThreadPool pool(worker_count);
    std::vector<std::future<WorkerOutput>> futures;
    futures.reserve(worker_count);
    for (std::size_t w = 0; w < worker_count; ++w) futures.push_back(pool.submit(run_worker));
    for (auto& f : futures) {
      auto local = f.get();
      summary.pairs_compared += local.pairs_compared;
      reported.insert(reported.end(), std::make_move_iterator(local.reported.begin()),
                      std::make_move_iterator(local.reported.end()));
      for (const auto& c : local.top) keep_top_pair(top_pairs, c, subs);
    }
  }
  summary.compare_ms = std::chrono::duration<double, std::milli>(Clock::now() - compare_start).count();

  std::sort(reported.begin(), reported.end(),
            [&](const PairResult& l, const PairResult& r) { return pair_before(l, r, subs); });
  summary.pairs_reported = reported.size();
  std::sort(summary.errors.begin(), summary.errors.end());

  auto parent = output.parent_path().empty() ? std::filesystem::path(".") : output.parent_path();
  std::filesystem::create_directories(parent);
  std::string tmpl = (parent / ".mila-tmp-XXXXXX").string();
  if (!mkdtemp(tmpl.data())) throw std::runtime_error("cannot create temporary output directory");

  TempDirGuard guard{tmpl};
  write_reports(tmpl, summary, subs, reported, top_pairs);
  std::filesystem::rename(tmpl, output);
  guard.committed = true;

  summary.total_ms = std::chrono::duration<double, std::milli>(Clock::now() - total_start).count();
  return summary;
}

}  // namespace mila
