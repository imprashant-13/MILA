#pragma once

#include "mila/pipeline.hpp"

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mila {

struct ConfusionMatrix {
  std::size_t tp = 0;
  std::size_t fp = 0;
  std::size_t tn = 0;
  std::size_t fn = 0;
};

struct EvalMetrics {
  ConfusionMatrix matrix;
  double precision = 0.0;
  double recall = 0.0;
  double f1 = 0.0;
};

struct LabelEntry {
  std::string submission_a;
  std::string submission_b;
  int label = 0;
  std::string relationship;
  std::string split;
  std::string family;
};

struct EvaluationOptions {
  std::filesystem::path dataset_dir;
  std::string split = "test";
  std::vector<std::filesystem::path> starter_files;
  std::size_t kgram_size = 10;
  std::size_t max_gap = 6;
  double threshold = 0.25;
  std::optional<double> containment_threshold;
  NormalizationMode normalization = NormalizationMode::LocalConsistent;
  MatchMode match_mode = MatchMode::Exact;
};

struct EvaluationResult {
  std::size_t pairs_evaluated = 0;
  EvalMetrics overall;
  std::map<std::string, std::size_t> relationship_hits;
  std::map<std::string, std::size_t> relationship_total;
  std::vector<std::string> errors;
};

EvalMetrics compute_metrics(const ConfusionMatrix& cm);
std::vector<LabelEntry> load_labels_csv(const std::filesystem::path& csv_path);

EvaluationResult run_evaluation(const EvaluationOptions& options);
EvaluationResult run_evaluation(const std::filesystem::path& dataset_dir,
                                std::string_view split,
                                std::size_t kgram_size,
                                double threshold);

}  // namespace mila
