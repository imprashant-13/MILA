#include "mila/evaluation.hpp"

#include "mila/pipeline.hpp"
#include "mila/tokenizer.hpp"

#include <cmath>
#include <fstream>
#include <stdexcept>
#include <unordered_map>

namespace mila {
namespace {

// Stateful RFC 4180 CSV reader supporting CRLF, quoted newlines, escaped quotes, and strict closing quotes.
bool read_csv_record(std::istream& in, std::vector<std::string>& out, std::size_t& line_no) {
  out.clear();
  std::string field;
  bool in_quotes = false, closed = false, saw_any = false;

  auto finish_field = [&]() {
    out.push_back(std::move(field));
    field.clear();
    closed = false;
  };

  for (int ch = in.get(); ch != std::char_traits<char>::eof(); ch = in.get()) {
    const char c = static_cast<char>(ch);
    saw_any = true;
    if (in_quotes) {
      if (c == '"' && in.peek() == '"') {
        in.get();
        field.push_back('"');
      } else if (c == '"') {
        in_quotes = false;
        closed = true;
      } else {
        if (c == '\n') ++line_no;
        field.push_back(c);
      }
      continue;
    }
    if (c == ',') {
      finish_field();
    } else if (c == '\r' || c == '\n') {
      if (c == '\r' && in.peek() == '\n') in.get();
      ++line_no;
      finish_field();
      return true;
    } else if (closed) {
      throw std::runtime_error("invalid character after closing CSV quote");
    } else if (c == '"') {
      if (!field.empty()) throw std::runtime_error("invalid CSV quote");
      in_quotes = true;
    } else {
      field.push_back(c);
    }
  }

  if (in_quotes) throw std::runtime_error("unterminated CSV quote");
  if (!saw_any) return false;
  out.push_back(std::move(field));
  return true;
}

void check_threshold(double value, const char* name) {
  if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
    throw std::invalid_argument(std::string(name) + " must be between 0 and 1");
  }
}

}  // namespace

EvalMetrics compute_metrics(const ConfusionMatrix& cm) {
  const auto pred_pos = cm.tp + cm.fp;
  const auto act_pos = cm.tp + cm.fn;
  const double p = pred_pos ? static_cast<double>(cm.tp) / static_cast<double>(pred_pos) : 0.0;
  const double r = act_pos ? static_cast<double>(cm.tp) / static_cast<double>(act_pos) : 0.0;
  return {cm, p, r, (p + r) > 0.0 ? (2.0 * p * r) / (p + r) : 0.0};
}

std::vector<LabelEntry> load_labels_csv(const std::filesystem::path& csv_path) {
  std::ifstream in(csv_path, std::ios::binary);
  if (!in) throw std::runtime_error("cannot open labels CSV: " + csv_path.string());

  const std::vector<std::string> header{
      "submission_a", "submission_b", "label", "relationship", "split", "family"};
  std::vector<std::string> cols;
  std::size_t line_no = 1;
  if (!read_csv_record(in, cols, line_no)) throw std::runtime_error("invalid labels CSV header");
  if (!cols.empty() && cols[0].starts_with("\xEF\xBB\xBF")) cols[0].erase(0, 3);
  if (cols != header) throw std::runtime_error("invalid labels CSV header");

  std::vector<LabelEntry> entries;
  while (read_csv_record(in, cols, line_no)) {
    if (cols.size() == 1 && cols[0].empty()) continue;
    if (cols.size() != 6) throw std::runtime_error("invalid labels CSV row " + std::to_string(line_no));
    for (const auto& f : cols) {
      if (f.empty()) throw std::runtime_error("empty field on CSV row " + std::to_string(line_no));
    }
    if (cols[4] != "dev" && cols[4] != "test") {
      throw std::runtime_error("invalid split on CSV row " + std::to_string(line_no));
    }
    if (cols[2] != "0" && cols[2] != "1") {
      throw std::runtime_error("invalid label on CSV row " + std::to_string(line_no));
    }
    entries.push_back({cols[0], cols[1], cols[2] == "1" ? 1 : 0, cols[3], cols[4], cols[5]});
  }
  if (in.bad()) throw std::runtime_error("error reading labels CSV");
  return entries;
}

EvaluationResult run_evaluation(const EvaluationOptions& options) {
  if (options.split != "dev" && options.split != "test" && options.split != "all") {
    throw std::invalid_argument("split must be dev, test, or all");
  }
  if (options.kgram_size == 0) throw std::invalid_argument("k-gram size must be at least 1");
  check_threshold(options.threshold, "threshold");
  if (options.containment_threshold) check_threshold(*options.containment_threshold, "containment threshold");

  StarterFilter starter;
  const StarterFilter* starter_ptr = nullptr;
  if (!options.starter_files.empty()) {
    std::vector<std::vector<NormalizedToken>> docs;
    for (const auto& path : options.starter_files) {
      const auto tok = tokenize_file(path);
      if (!tok.ok) throw std::invalid_argument("cannot tokenize starter file " + path.string() + ": " + tok.error);
      if (!tok.is_empty) docs.push_back(normalize_tokens(tok.tokens, options.normalization));
    }
    starter = build_starter_filter(std::move(docs), options.kgram_size);
    starter_ptr = &starter;
  }

  struct CachedFile {
    std::vector<NormalizedToken> tokens;
    std::vector<Fingerprint> fingerprints;
    std::vector<std::uint8_t> starter_mask;
  };
  const auto labels = load_labels_csv(options.dataset_dir / "labels.csv");
  std::unordered_map<std::string, CachedFile> cache;
  cache.reserve(labels.size() * 2);

  auto load = [&](const std::string& rel) -> const CachedFile& {
    if (auto it = cache.find(rel); it != cache.end()) return it->second;
    const auto tok = tokenize_file(options.dataset_dir / rel);
    if (!tok.ok) throw std::runtime_error(rel + ": " + tok.error);
    if (tok.is_empty) throw std::runtime_error(rel + ": empty file");
    CachedFile f;
    f.tokens = normalize_tokens(tok.tokens, options.normalization);
    f.fingerprints = build_fingerprints(f.tokens, options.kgram_size);
    if (starter_ptr && !starter_ptr->index.empty()) {
      f.starter_mask = build_starter_mask(*starter_ptr, f.tokens, f.fingerprints);
    }
    return cache.emplace(rel, std::move(f)).first->second;
  };

  EvaluationResult result;
  ConfusionMatrix cm;
  for (const auto& entry : labels) {
    if (options.split != "all" && entry.split != options.split) continue;
    try {
      const auto& a = load(entry.submission_a);
      const auto& b = load(entry.submission_b);
      ++result.pairs_evaluated;
      ++result.relationship_total[entry.relationship];
      const auto* ma = a.starter_mask.empty() ? nullptr : &a.starter_mask;
      const auto* mb = b.starter_mask.empty() ? nullptr : &b.starter_mask;
      const auto m = options.match_mode == MatchMode::Exact
                         ? compare_fingerprinted(a.tokens, b.tokens, a.fingerprints, b.fingerprints,
                                                 options.kgram_size, options.normalization, ma, mb)
                         : compare_approximate(a.tokens, b.tokens, options.kgram_size, options.max_gap,
                                               options.normalization, ma, mb);
      const bool pred = !m.regions.empty() &&
                        (m.similarity >= options.threshold ||
                         (options.containment_threshold &&
                          m.max_containment >= *options.containment_threshold));
      if (entry.label == 1 && pred) {
        ++cm.tp;
        ++result.relationship_hits[entry.relationship];
      } else if (pred) {
        ++cm.fp;
      } else if (entry.label == 1) {
        ++cm.fn;
      } else {
        ++cm.tn;
      }
    } catch (const std::exception& err) {
      result.errors.push_back(err.what());
    }
  }
  result.overall = compute_metrics(cm);
  return result;
}

EvaluationResult run_evaluation(const std::filesystem::path& dataset_dir,
                                std::string_view split,
                                std::size_t kgram_size,
                                double threshold) {
  return run_evaluation({dataset_dir, std::string(split), {}, kgram_size, 6, threshold, {},
                         NormalizationMode::Consistent, MatchMode::Exact});
}

}  // namespace mila
