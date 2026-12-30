#pragma once

#include "mila/pipeline.hpp"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mila {

enum class ComparisonType {
  CurrentCurrent,
  CurrentHistorical
};

struct AnalysisOptions {
  std::filesystem::path current_dir;
  std::optional<std::filesystem::path> historical_dir;
  std::filesystem::path output_dir;
  std::vector<std::filesystem::path> starter_files;
  std::size_t threads = 0;  // 0 selects automatically based on hardware concurrency.
  std::size_t kgram_size = 10;
  std::size_t max_gap = 6;
  double threshold = 0.0;
  std::optional<double> containment_threshold;
  NormalizationMode normalization = NormalizationMode::LocalConsistent;
  MatchMode match_mode = MatchMode::Exact;
};

struct AnalysisSummary {
  std::size_t current_discovered = 0;
  std::size_t historical_discovered = 0;
  std::size_t current_valid = 0;
  std::size_t historical_valid = 0;
  std::size_t starter_files_loaded = 0;
  std::size_t skipped_or_failed = 0;
  std::size_t pairs_compared = 0;
  std::size_t pairs_reported = 0;
  std::size_t threads_used = 1;
  std::size_t kgram_size = 10;
  std::size_t max_gap = 6;
  double threshold = 0.0;
  std::optional<double> containment_threshold;
  NormalizationMode normalization = NormalizationMode::LocalConsistent;
  MatchMode match_mode = MatchMode::Exact;
  double preprocess_ms = 0.0;
  double compare_ms = 0.0;
  double total_ms = 0.0;
  std::filesystem::path output_dir;
  std::vector<std::string> errors;
};

std::string csv_escape(std::string_view value);
std::string pair_report_filename(std::string_view id_a, std::string_view id_b);
AnalysisSummary run_analysis(const AnalysisOptions& options);

}  // namespace mila
