#pragma once

#include "mila/tokenizer.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace mila {

enum class NormalizationMode {
  Consistent,       // Global per-file VAR_1, VAR_2, ... numbering.
  Structural,       // Uniform "ID" placeholder for every identifier.
  LocalConsistent,  // Indexed as "ID", verified with region-local 1-to-1 identifier bijection.
};

enum class MatchMode {
  Exact,
  Approximate,
};

constexpr const char* to_string(NormalizationMode mode) noexcept {
  switch (mode) {
    case NormalizationMode::Consistent:
      return "consistent";
    case NormalizationMode::Structural:
      return "structural";
    case NormalizationMode::LocalConsistent:
      return "local";
  }
  return "consistent";
}

constexpr const char* to_string(MatchMode mode) noexcept {
  switch (mode) {
    case MatchMode::Exact:
      return "exact";
    case MatchMode::Approximate:
      return "approximate";
  }
  return "exact";
}

struct NormalizedToken {
  TokenKind kind = TokenKind::Unknown;
  std::string normalized;
  std::string original;
  unsigned line = 0;
  unsigned column = 0;
  unsigned start_offset = 0;
  unsigned end_offset = 0;
};

struct Fingerprint {
  std::uint64_t hash = 0;
  std::size_t start = 0;
};

// Half-open token index ranges: [start_a, end_a) and [start_b, end_b).
struct MatchRegion {
  std::size_t start_a = 0;
  std::size_t end_a = 0;
  std::size_t start_b = 0;
  std::size_t end_b = 0;
};

struct PairMetrics {
  std::vector<MatchRegion> regions;
  std::size_t longest_region = 0;
  std::size_t excluded_tokens_a = 0;
  std::size_t excluded_tokens_b = 0;
  std::size_t approx_chains = 0;
  std::size_t gap_tokens = 0;
  double coverage_a = 0.0;
  double coverage_b = 0.0;
  double similarity = 0.0;
  double containment_a = 0.0;
  double containment_b = 0.0;
  double max_containment = 0.0;
  std::size_t hot_kgrams_skipped = 0;
};

struct StarterFilter {
  std::size_t kgram_size = 0;
  std::vector<std::vector<NormalizedToken>> documents;
  std::unordered_map<std::uint64_t, std::vector<std::pair<std::size_t, std::size_t>>> index;
};

std::vector<NormalizedToken> normalize_tokens(const std::vector<Token>& tokens,
                                              NormalizationMode mode = NormalizationMode::Consistent);

std::uint64_t token_hash(TokenKind kind, std::string_view normalized);
std::vector<Fingerprint> build_fingerprints(const std::vector<NormalizedToken>& tokens,
                                            std::size_t kgram_size);

StarterFilter build_starter_filter(std::vector<std::vector<NormalizedToken>> starter_docs,
                                   std::size_t kgram_size);

std::vector<std::uint8_t> build_starter_mask(const StarterFilter& filter,
                                             const std::vector<NormalizedToken>& tokens,
                                             const std::vector<Fingerprint>& fingerprints);

double symmetric_similarity(double coverage_a, double coverage_b);

PairMetrics compare_baseline(const std::vector<NormalizedToken>& tokens_a,
                             const std::vector<NormalizedToken>& tokens_b,
                             std::size_t kgram_size,
                             NormalizationMode mode = NormalizationMode::Consistent,
                             const std::vector<std::uint8_t>* starter_mask_a = nullptr,
                             const std::vector<std::uint8_t>* starter_mask_b = nullptr);

PairMetrics compare_fingerprinted(const std::vector<NormalizedToken>& tokens_a,
                                  const std::vector<NormalizedToken>& tokens_b,
                                  const std::vector<Fingerprint>& fp_a,
                                  const std::vector<Fingerprint>& fp_b,
                                  std::size_t kgram_size,
                                  NormalizationMode mode = NormalizationMode::Consistent,
                                  const std::vector<std::uint8_t>* starter_mask_a = nullptr,
                                  const std::vector<std::uint8_t>* starter_mask_b = nullptr);

PairMetrics compare_fingerprinted(const std::vector<NormalizedToken>& tokens_a,
                                  const std::vector<NormalizedToken>& tokens_b,
                                  std::size_t kgram_size,
                                  NormalizationMode mode = NormalizationMode::Consistent,
                                  const std::vector<std::uint8_t>* starter_mask_a = nullptr,
                                  const std::vector<std::uint8_t>* starter_mask_b = nullptr);

PairMetrics compare_approximate(const std::vector<NormalizedToken>& tokens_a,
                                const std::vector<NormalizedToken>& tokens_b,
                                std::size_t kgram_size,
                                std::size_t max_gap,
                                NormalizationMode mode = NormalizationMode::LocalConsistent,
                                const std::vector<std::uint8_t>* starter_mask_a = nullptr,
                                const std::vector<std::uint8_t>* starter_mask_b = nullptr);

PairMetrics compare_approximate(const std::vector<NormalizedToken>& tokens_a,
                                const std::vector<NormalizedToken>& tokens_b,
                                const std::vector<Fingerprint>& anchor_fp_a,
                                const std::vector<Fingerprint>& anchor_fp_b,
                                std::size_t kgram_size,
                                std::size_t max_gap,
                                NormalizationMode mode = NormalizationMode::LocalConsistent,
                                const std::vector<std::uint8_t>* starter_mask_a = nullptr,
                                const std::vector<std::uint8_t>* starter_mask_b = nullptr);

}  // namespace mila
