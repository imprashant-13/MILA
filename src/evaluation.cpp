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
bool read_csv_record(std::istream& input, std::vector<std::string>& out, std::size_t& line_no) {
  out.clear();

  std::string field;
  bool in_quotes = false;
  bool saw_any = false;
  bool field_closed = false;

  int ch = 0;
  while ((ch = input.get()) != std::char_traits<char>::eof()) {
    const char c = static_cast<char>(ch);
    saw_any = true;

    if (in_quotes) {
      if (c == '"') {
        if (input.peek() == '"') {
          input.get();
          field.push_back('"');
        } else {
          in_quotes = false;
          field_closed = true;
        }
      } else {
        if (c == '\n') {
          ++line_no;
        }
        field.push_back(c);
      }
      continue;
    }

    if (field_closed) {
      if (c == ',') {
        out.push_back(std::move(field));
        field.clear();
        field_closed = false;
        continue;
      }
      if (c == '\r') {
        if (input.peek() == '\n') {
          input.get();
        }
        ++line_no;
        out.push_back(std::move(field));
        return true;
      }
      if (c == '\n') {
        ++line_no;
        out.push_back(std::move(field));
        return true;
      }
      throw std::runtime_error("invalid character after closing CSV quote");
    }

    if (c == '"') {
      if (!field.empty()) {
        throw std::runtime_error("invalid CSV quote");
      }
      in_quotes = true;
    } else if (c == ',') {
      out.push_back(std::move(field));
      field.clear();
    } else if (c == '\r') {
      if (input.peek() == '\n') {
        input.get();
      }
      ++line_no;
      out.push_back(std::move(field));
      return true;
    } else if (c == '\n') {
      ++line_no;
      out.push_back(std::move(field));
      return true;
    } else {
      field.push_back(c);
    }
  }

  if (in_quotes) {
    throw std::runtime_error("unterminated CSV quote");
  }
  if (!saw_any) {
    return false;
  }

  out.push_back(std::move(field));
  return true;
}

}  // namespace

EvalMetrics compute_metrics(const ConfusionMatrix& cm) {
  EvalMetrics metrics;
  metrics.matrix = cm;

  const auto predicted_positive = cm.tp + cm.fp;
  const auto actual_positive = cm.tp + cm.fn;

  metrics.precision = predicted_positive > 0
      ? static_cast<double>(cm.tp) / static_cast<double>(predicted_positive)
      : 0.0;
  metrics.recall = actual_positive > 0
      ? static_cast<double>(cm.tp) / static_cast<double>(actual_positive)
      : 0.0;

  const double denom = metrics.precision + metrics.recall;
  metrics.f1 = denom > 0.0 ? (2.0 * metrics.precision * metrics.recall) / denom : 0.0;
  return metrics;
}

std::vector<LabelEntry> load_labels_csv(const std::filesystem::path& csv_path) {
  std::ifstream input(csv_path, std::ios::binary);
  if (!input) {
    throw std::runtime_error("cannot open labels CSV: " + csv_path.string());
  }

  const std::vector<std::string> expected_header{
      "submission_a", "submission_b", "label", "relationship", "split", "family"};

  std::vector<std::string> cols;
  std::size_t line_no = 1;

  if (!read_csv_record(input, cols, line_no)) {
    throw std::runtime_error("invalid labels CSV header");
  }
  if (!cols.empty() && cols[0].size() >= 3 && cols[0].compare(0, 3, "\xEF\xBB\xBF") == 0) {
    cols[0].erase(0, 3);
  }
  if (cols != expected_header) {
    throw std::runtime_error("invalid labels CSV header");
  }

  std::vector<LabelEntry> entries;
  while (read_csv_record(input, cols, line_no)) {
    if (cols.size() == 1 && cols[0].empty()) {
      continue;
    }
    if (cols.size() != 6) {
      throw std::runtime_error("invalid labels CSV row " + std::to_string(line_no));
    }

    for (const auto& field : cols) {
      if (field.empty()) {
        throw std::runtime_error("empty field on CSV row " + std::to_string(line_no));
      }
    }
    if (cols[4] != "dev" && cols[4] != "test") {
      throw std::runtime_error("invalid split on CSV row " + std::to_string(line_no));
    }
    if (cols[2] != "0" && cols[2] != "1") {
      throw std::runtime_error("invalid label on CSV row " + std::to_string(line_no));
    }
    const int label = cols[2] == "1" ? 1 : 0;

    entries.push_back({cols[0], cols[1], label, cols[3], cols[4], cols[5]});
  }

  if (input.bad()) {
    throw std::runtime_error("error reading labels CSV");
  }

  return entries;
}

EvaluationResult run_evaluation(const EvaluationOptions& options) {
  if (options.split != "dev" && options.split != "test" && options.split != "all") {
    throw std::invalid_argument("split must be dev, test, or all");
  }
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

  StarterFilter starter_filter;
  const StarterFilter* starter_ptr = nullptr;
  if (!options.starter_files.empty()) {
    std::vector<std::vector<NormalizedToken>> starter_docs;
    for (const auto& path : options.starter_files) {
      const auto tokenized = tokenize_file(path);
      if (!tokenized.ok) {
        throw std::invalid_argument("cannot tokenize starter file " + path.string() + ": " + tokenized.error);
      }
      if (!tokenized.is_empty) {
        starter_docs.push_back(normalize_tokens(tokenized.tokens, options.normalization));
      }
    }
    starter_filter = build_starter_filter(std::move(starter_docs), options.kgram_size);
    starter_ptr = &starter_filter;
  }

  struct CachedFile {
    std::vector<NormalizedToken> tokens;
    std::vector<Fingerprint> fingerprints;
    std::vector<std::uint8_t> starter_mask;
  };

  EvaluationResult result;
  ConfusionMatrix cm;

  const auto labels = load_labels_csv(options.dataset_dir / "labels.csv");
  std::unordered_map<std::string, CachedFile> cache;
  cache.reserve(labels.size() * 2);

  auto load_cached = [&](const std::string& rel_path) -> const CachedFile& {
    auto it = cache.find(rel_path);
    if (it != cache.end()) {
      return it->second;
    }

    const auto tokenized = tokenize_file(options.dataset_dir / rel_path);
    if (!tokenized.ok) {
      throw std::runtime_error(rel_path + ": " + tokenized.error);
    }
    if (tokenized.is_empty) {
      throw std::runtime_error(rel_path + ": empty file");
    }

    CachedFile file;
    file.tokens = normalize_tokens(tokenized.tokens, options.normalization);
    file.fingerprints = build_fingerprints(file.tokens, options.kgram_size);
    if (starter_ptr && !starter_ptr->index.empty()) {
      file.starter_mask = build_starter_mask(*starter_ptr, file.tokens, file.fingerprints);
    }
    return cache.emplace(rel_path, std::move(file)).first->second;
  };

  for (const auto& entry : labels) {
    if (options.split != "all" && entry.split != options.split) {
      continue;
    }

    try {
      const auto& file_a = load_cached(entry.submission_a);
      const auto& file_b = load_cached(entry.submission_b);
      ++result.pairs_evaluated;
      ++result.relationship_total[entry.relationship];
      const auto* mask_a = file_a.starter_mask.empty() ? nullptr : &file_a.starter_mask;
      const auto* mask_b = file_b.starter_mask.empty() ? nullptr : &file_b.starter_mask;

      const auto metrics = options.match_mode == MatchMode::Exact
          ? compare_fingerprinted(file_a.tokens, file_b.tokens,
                                  file_a.fingerprints, file_b.fingerprints,
                                  options.kgram_size, options.normalization,
                                  mask_a, mask_b)
          : compare_approximate(file_a.tokens, file_b.tokens,
                                options.kgram_size, options.max_gap,
                                options.normalization, mask_a, mask_b);

      const bool passes_similarity = metrics.similarity >= options.threshold;
      const bool passes_containment =
          options.containment_threshold.has_value() &&
          metrics.max_containment >= *options.containment_threshold;
      const bool predicted_positive =
          !metrics.regions.empty() && (passes_similarity || passes_containment);
      if (entry.label == 1 && predicted_positive) {
        ++cm.tp;
        ++result.relationship_hits[entry.relationship];
      } else if (predicted_positive) {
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
  EvaluationOptions options;
  options.dataset_dir = dataset_dir;
  options.split = std::string(split);
  options.kgram_size = kgram_size;
  options.threshold = threshold;
  options.normalization = NormalizationMode::Consistent;
  options.match_mode = MatchMode::Exact;
  return run_evaluation(options);
}

}  // namespace mila
