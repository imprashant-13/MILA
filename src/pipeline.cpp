#include "mila/pipeline.hpp"

#include <algorithm>
#include <stdexcept>
#include <tuple>
#include <unordered_map>

namespace mila {
namespace {

constexpr std::uint64_t kRollingBase = 0x9e3779b185ebca87ULL;

bool tokens_equal(const NormalizedToken& a, const NormalizedToken& b) {
  return a.kind == b.kind && a.normalized == b.normalized;
}

bool is_masked(const std::vector<std::uint8_t>* mask, std::size_t index) {
  return mask != nullptr && index < mask->size() && (*mask)[index] != 0;
}

std::uint64_t splitmix64(std::uint64_t value) {
  value ^= value >> 30;
  value *= 0xbf58476d1ce4e5b9ULL;
  value ^= value >> 27;
  value *= 0x94d049bb133111ebULL;
  return value ^ (value >> 31);
}

struct IdBijection {
  std::unordered_map<std::string_view, std::string_view> a_to_b;
  std::unordered_map<std::string_view, std::string_view> b_to_a;

  bool try_pair(const NormalizedToken& tok_a, const NormalizedToken& tok_b) {
    if (tok_a.kind != TokenKind::Identifier) {
      return true;
    }
    const std::string_view name_a = tok_a.original;
    const std::string_view name_b = tok_b.original;

    auto it_ab = a_to_b.find(name_a);
    if (it_ab != a_to_b.end()) {
      return it_ab->second == name_b;
    }
    if (b_to_a.contains(name_b)) {
      return false;
    }

    a_to_b.emplace(name_a, name_b);
    b_to_a.emplace(name_b, name_a);
    return true;
  }
};

void sort_and_dedup_regions(std::vector<MatchRegion>& regions) {
  std::sort(regions.begin(), regions.end(), [](const MatchRegion& lhs, const MatchRegion& rhs) {
    return std::tie(lhs.start_a, lhs.end_a, lhs.start_b, lhs.end_b) <
           std::tie(rhs.start_a, rhs.end_a, rhs.start_b, rhs.end_b);
  });

  auto same_region = [](const MatchRegion& lhs, const MatchRegion& rhs) {
    return lhs.start_a == rhs.start_a && lhs.end_a == rhs.end_a &&
           lhs.start_b == rhs.start_b && lhs.end_b == rhs.end_b;
  };
  regions.erase(std::unique(regions.begin(), regions.end(), same_region), regions.end());
}

PairMetrics compute_pair_metrics(std::vector<MatchRegion> regions,
                                 std::size_t size_a,
                                 std::size_t size_b,
                                 const std::vector<std::uint8_t>* starter_mask_a,
                                 const std::vector<std::uint8_t>* starter_mask_b,
                                 std::size_t approx_chains = 0,
                                 std::size_t gap_tokens = 0) {
  PairMetrics result;
  result.regions = std::move(regions);
  result.approx_chains = approx_chains;
  result.gap_tokens = gap_tokens;

  std::vector<std::uint8_t> covered_a(size_a, 0);
  std::vector<std::uint8_t> covered_b(size_b, 0);

  for (const auto& region : result.regions) {
    result.longest_region = std::max(result.longest_region, region.end_a - region.start_a);

    for (std::size_t i = region.start_a; i < region.end_a; ++i) {
      if (!is_masked(starter_mask_a, i)) {
        covered_a[i] = 1;
      }
    }
    for (std::size_t j = region.start_b; j < region.end_b; ++j) {
      if (!is_masked(starter_mask_b, j)) {
        covered_b[j] = 1;
      }
    }
  }

  std::size_t excluded_a = 0;
  std::size_t excluded_b = 0;
  for (std::size_t i = 0; i < size_a; ++i) {
    if (is_masked(starter_mask_a, i)) {
      ++excluded_a;
    }
  }
  for (std::size_t j = 0; j < size_b; ++j) {
    if (is_masked(starter_mask_b, j)) {
      ++excluded_b;
    }
  }

  result.excluded_tokens_a = excluded_a;
  result.excluded_tokens_b = excluded_b;

  const std::size_t comparable_a = size_a - excluded_a;
  const std::size_t comparable_b = size_b - excluded_b;

  const auto count_a = static_cast<std::size_t>(std::count(covered_a.begin(), covered_a.end(), std::uint8_t{1}));
  const auto count_b = static_cast<std::size_t>(std::count(covered_b.begin(), covered_b.end(), std::uint8_t{1}));

  result.coverage_a = comparable_a > 0 ? static_cast<double>(count_a) / static_cast<double>(comparable_a) : 0.0;
  result.coverage_b = comparable_b > 0 ? static_cast<double>(count_b) / static_cast<double>(comparable_b) : 0.0;
  result.similarity = symmetric_similarity(result.coverage_a, result.coverage_b);
  return result;
}

bool try_verify_and_extend(const std::vector<NormalizedToken>& tokens_a,
                           const std::vector<NormalizedToken>& tokens_b,
                           std::size_t start_a,
                           std::size_t start_b,
                           std::size_t kgram_size,
                           NormalizationMode mode,
                           const std::vector<std::uint8_t>* starter_mask_a,
                           const std::vector<std::uint8_t>* starter_mask_b,
                           MatchRegion& out_region) {
  for (std::size_t offset = 0; offset < kgram_size; ++offset) {
    const std::size_t ia = start_a + offset;
    const std::size_t ib = start_b + offset;
    if (is_masked(starter_mask_a, ia) || is_masked(starter_mask_b, ib)) {
      return false;
    }
    if (!tokens_equal(tokens_a[ia], tokens_b[ib])) {
      return false;
    }
  }

  IdBijection bijection;
  if (mode == NormalizationMode::LocalConsistent) {
    for (std::size_t offset = 0; offset < kgram_size; ++offset) {
      if (!bijection.try_pair(tokens_a[start_a + offset], tokens_b[start_b + offset])) {
        return false;
      }
    }
  }

  std::size_t end_a = start_a + kgram_size;
  std::size_t end_b = start_b + kgram_size;

  while (start_a > 0 && start_b > 0) {
    const std::size_t prev_a = start_a - 1;
    const std::size_t prev_b = start_b - 1;
    if (is_masked(starter_mask_a, prev_a) || is_masked(starter_mask_b, prev_b)) {
      break;
    }
    if (!tokens_equal(tokens_a[prev_a], tokens_b[prev_b])) {
      break;
    }
    if (mode == NormalizationMode::LocalConsistent &&
        !bijection.try_pair(tokens_a[prev_a], tokens_b[prev_b])) {
      break;
    }
    --start_a;
    --start_b;
  }

  while (end_a < tokens_a.size() && end_b < tokens_b.size()) {
    if (is_masked(starter_mask_a, end_a) || is_masked(starter_mask_b, end_b)) {
      break;
    }
    if (!tokens_equal(tokens_a[end_a], tokens_b[end_b])) {
      break;
    }
    if (mode == NormalizationMode::LocalConsistent &&
        !bijection.try_pair(tokens_a[end_a], tokens_b[end_b])) {
      break;
    }
    ++end_a;
    ++end_b;
  }

  out_region = {start_a, end_a, start_b, end_b};
  return true;
}

}  // namespace

std::vector<NormalizedToken> normalize_tokens(const std::vector<Token>& tokens, NormalizationMode mode) {
  std::unordered_map<std::string, std::size_t> identifier_ids;
  std::vector<NormalizedToken> out;
  out.reserve(tokens.size());

  for (const auto& token : tokens) {
    std::string normalized = token.spelling;
    if (token.kind == TokenKind::Identifier) {
      if (mode == NormalizationMode::Consistent) {
        auto [it, inserted] = identifier_ids.try_emplace(token.spelling, identifier_ids.size() + 1);
        normalized = "VAR_" + std::to_string(it->second);
      } else {
        normalized = "ID";
      }
    }

    out.push_back({
        token.kind,
        std::move(normalized),
        token.spelling,
        token.line,
        token.column,
        token.start_offset,
        token.end_offset,
    });
  }

  return out;
}

std::uint64_t token_hash(TokenKind kind, std::string_view normalized) {
  std::uint64_t hash = 14695981039346656037ULL;
  auto feed_byte = [&hash](std::uint8_t byte) {
    hash ^= byte;
    hash *= 1099511628211ULL;
  };

  feed_byte(static_cast<std::uint8_t>(kind));
  const auto length = static_cast<std::uint64_t>(normalized.size());
  for (unsigned shift = 0; shift < 8; ++shift) {
    feed_byte(static_cast<std::uint8_t>(length >> (shift * 8)));
  }
  for (unsigned char byte : normalized) {
    feed_byte(byte);
  }

  return splitmix64(hash);
}

std::vector<Fingerprint> build_fingerprints(const std::vector<NormalizedToken>& tokens,
                                            std::size_t kgram_size) {
  if (kgram_size == 0) {
    throw std::invalid_argument("k-gram size must be at least 1");
  }
  if (tokens.size() < kgram_size) {
    return {};
  }

  std::vector<std::uint64_t> values;
  values.reserve(tokens.size());
  for (const auto& token : tokens) {
    values.push_back(token_hash(token.kind, token.normalized));
  }

  std::uint64_t highest_power = 1;
  for (std::size_t i = 1; i < kgram_size; ++i) {
    highest_power *= kRollingBase;
  }

  std::uint64_t hash = 0;
  for (std::size_t i = 0; i < kgram_size; ++i) {
    hash = hash * kRollingBase + values[i];
  }

  std::vector<Fingerprint> fingerprints;
  fingerprints.reserve(tokens.size() - kgram_size + 1);
  fingerprints.push_back({hash, 0});

  for (std::size_t start = 1; start + kgram_size <= tokens.size(); ++start) {
    hash = (hash - values[start - 1] * highest_power) * kRollingBase + values[start + kgram_size - 1];
    fingerprints.push_back({hash, start});
  }

  return fingerprints;
}

StarterFilter build_starter_filter(std::vector<std::vector<NormalizedToken>> starter_docs,
                                   std::size_t kgram_size) {
  if (kgram_size == 0) {
    throw std::invalid_argument("k-gram size must be at least 1");
  }

  StarterFilter filter;
  filter.kgram_size = kgram_size;
  filter.documents = std::move(starter_docs);

  for (std::size_t doc_idx = 0; doc_idx < filter.documents.size(); ++doc_idx) {
    const auto fps = build_fingerprints(filter.documents[doc_idx], kgram_size);
    for (const auto& fp : fps) {
      filter.index[fp.hash].emplace_back(doc_idx, fp.start);
    }
  }

  return filter;
}

std::vector<std::uint8_t> build_starter_mask(const StarterFilter& filter,
                                             const std::vector<NormalizedToken>& tokens,
                                             const std::vector<Fingerprint>& fingerprints) {
  std::vector<std::uint8_t> mask(tokens.size(), 0);
  if (filter.kgram_size == 0 || filter.index.empty()) {
    return mask;
  }

  const std::size_t k = filter.kgram_size;
  for (const auto& fp : fingerprints) {
    auto found = filter.index.find(fp.hash);
    if (found == filter.index.end()) {
      continue;
    }
    if (fp.start + k > tokens.size()) {
      continue;
    }

    for (const auto& [doc_idx, starter_start] : found->second) {
      const auto& doc = filter.documents[doc_idx];
      bool exact_match = true;
      for (std::size_t offset = 0; offset < k; ++offset) {
        if (!tokens_equal(tokens[fp.start + offset], doc[starter_start + offset])) {
          exact_match = false;
          break;
        }
      }
      if (exact_match) {
        std::fill(mask.begin() + static_cast<std::ptrdiff_t>(fp.start),
                  mask.begin() + static_cast<std::ptrdiff_t>(fp.start + k),
                  1);
        break;
      }
    }
  }

  return mask;
}

double symmetric_similarity(double coverage_a, double coverage_b) {
  if (coverage_a <= 0.0 && coverage_b <= 0.0) {
    return 0.0;
  }
  return (2.0 * coverage_a * coverage_b) / (coverage_a + coverage_b);
}

PairMetrics compare_baseline(const std::vector<NormalizedToken>& tokens_a,
                             const std::vector<NormalizedToken>& tokens_b,
                             std::size_t kgram_size,
                             NormalizationMode mode,
                             const std::vector<std::uint8_t>* starter_mask_a,
                             const std::vector<std::uint8_t>* starter_mask_b) {
  if (kgram_size == 0) {
    throw std::invalid_argument("k-gram size must be at least 1");
  }

  std::unordered_map<std::int64_t, std::size_t> covered_end_by_diagonal;
  std::vector<MatchRegion> regions;

  for (std::size_t i = 0; i + kgram_size <= tokens_a.size(); ++i) {
    for (std::size_t j = 0; j + kgram_size <= tokens_b.size(); ++j) {
      const auto diagonal = static_cast<std::int64_t>(i) - static_cast<std::int64_t>(j);
      auto covered_it = covered_end_by_diagonal.find(diagonal);
      if (covered_it != covered_end_by_diagonal.end() && i < covered_it->second) {
        continue;
      }

      MatchRegion region;
      if (!try_verify_and_extend(tokens_a, tokens_b, i, j, kgram_size, mode,
                                 starter_mask_a, starter_mask_b, region)) {
        continue;
      }

      regions.push_back(region);
      covered_end_by_diagonal[diagonal] = region.end_a;
    }
  }

  sort_and_dedup_regions(regions);
  return compute_pair_metrics(std::move(regions), tokens_a.size(), tokens_b.size(),
                              starter_mask_a, starter_mask_b);
}

PairMetrics compare_fingerprinted(const std::vector<NormalizedToken>& tokens_a,
                                  const std::vector<NormalizedToken>& tokens_b,
                                  const std::vector<Fingerprint>& fp_a,
                                  const std::vector<Fingerprint>& fp_b,
                                  std::size_t kgram_size,
                                  NormalizationMode mode,
                                  const std::vector<std::uint8_t>* starter_mask_a,
                                  const std::vector<std::uint8_t>* starter_mask_b) {
  if (kgram_size == 0) {
    throw std::invalid_argument("k-gram size must be at least 1");
  }

  std::unordered_map<std::uint64_t, std::vector<std::size_t>> positions_by_hash;
  for (const auto& fp : fp_b) {
    positions_by_hash[fp.hash].push_back(fp.start);
  }

  std::unordered_map<std::int64_t, std::size_t> covered_end_by_diagonal;
  std::vector<MatchRegion> regions;

  for (const auto& fp : fp_a) {
    auto found = positions_by_hash.find(fp.hash);
    if (found == positions_by_hash.end()) {
      continue;
    }

    const std::size_t i = fp.start;
    if (i + kgram_size > tokens_a.size()) {
      continue;
    }

    for (const std::size_t j : found->second) {
      if (j + kgram_size > tokens_b.size()) {
        continue;
      }

      const auto diagonal = static_cast<std::int64_t>(i) - static_cast<std::int64_t>(j);
      auto covered_it = covered_end_by_diagonal.find(diagonal);
      if (covered_it != covered_end_by_diagonal.end() && i < covered_it->second) {
        continue;
      }

      MatchRegion region;
      if (!try_verify_and_extend(tokens_a, tokens_b, i, j, kgram_size, mode,
                                 starter_mask_a, starter_mask_b, region)) {
        continue;
      }

      regions.push_back(region);
      covered_end_by_diagonal[diagonal] = region.end_a;
    }
  }

  sort_and_dedup_regions(regions);
  return compute_pair_metrics(std::move(regions), tokens_a.size(), tokens_b.size(),
                              starter_mask_a, starter_mask_b);
}

PairMetrics compare_fingerprinted(const std::vector<NormalizedToken>& tokens_a,
                                  const std::vector<NormalizedToken>& tokens_b,
                                  std::size_t kgram_size,
                                  NormalizationMode mode,
                                  const std::vector<std::uint8_t>* starter_mask_a,
                                  const std::vector<std::uint8_t>* starter_mask_b) {
  return compare_fingerprinted(tokens_a,
                               tokens_b,
                               build_fingerprints(tokens_a, kgram_size),
                               build_fingerprints(tokens_b, kgram_size),
                               kgram_size,
                               mode,
                               starter_mask_a,
                               starter_mask_b);
}

PairMetrics compare_approximate(const std::vector<NormalizedToken>& tokens_a,
                                const std::vector<NormalizedToken>& tokens_b,
                                std::size_t kgram_size,
                                std::size_t max_gap,
                                NormalizationMode mode,
                                const std::vector<std::uint8_t>* starter_mask_a,
                                const std::vector<std::uint8_t>* starter_mask_b) {
  if (kgram_size == 0) {
    throw std::invalid_argument("k-gram size must be at least 1");
  }

  // Use a shorter verified anchor to recover fragmented edits while requiring chains to reach kgram_size.
  const std::size_t anchor_k = kgram_size >= 6 ? std::max<std::size_t>(4, kgram_size / 2) : kgram_size;
  const auto anchors = compare_fingerprinted(
      tokens_a, tokens_b, anchor_k, mode, starter_mask_a, starter_mask_b).regions;

  if (anchors.empty()) {
    return compute_pair_metrics({}, tokens_a.size(), tokens_b.size(), starter_mask_a, starter_mask_b);
  }

  // Chain collinear non-overlapping anchors separated by <= max_gap tokens in both files.
  const std::size_t count = anchors.size();
  std::vector<std::size_t> best_len(count, 0);
  std::vector<std::size_t> chain_size(count, 1);
  std::vector<std::size_t> chain_gap(count, 0);
  std::vector<int> prev(count, -1);

  for (std::size_t idx = 0; idx < count; ++idx) {
    const std::size_t self_len = anchors[idx].end_a - anchors[idx].start_a;
    best_len[idx] = self_len;

    for (std::size_t p = 0; p < idx; ++p) {
      if (anchors[idx].start_a < anchors[p].end_a || anchors[idx].start_b < anchors[p].end_b) {
        continue;
      }
      const std::size_t gap_a = anchors[idx].start_a - anchors[p].end_a;
      const std::size_t gap_b = anchors[idx].start_b - anchors[p].end_b;
      if (gap_a > max_gap || gap_b > max_gap) {
        continue;
      }

      const std::size_t candidate = best_len[p] + self_len;
      if (candidate > best_len[idx]) {
        best_len[idx] = candidate;
        chain_size[idx] = chain_size[p] + 1;
        chain_gap[idx] = chain_gap[p] + std::max(gap_a, gap_b);
        prev[idx] = static_cast<int>(p);
      }
    }
  }

  // Accept anchors of length >= kgram_size OR verified collinear chains totaling >= kgram_size.
  std::vector<std::uint8_t> keep(count, 0);
  std::size_t approx_chains = 0;
  std::size_t total_gap_tokens = 0;

  std::vector<std::size_t> order(count);
  for (std::size_t i = 0; i < count; ++i) {
    order[i] = i;
  }
  std::sort(order.begin(), order.end(), [&](std::size_t lhs, std::size_t rhs) {
    if (best_len[lhs] != best_len[rhs]) {
      return best_len[lhs] > best_len[rhs];
    }
    return lhs < rhs;
  });

  for (const std::size_t end_idx : order) {
    if (best_len[end_idx] < kgram_size) {
      continue;
    }

    bool any_unclaimed = false;
    for (int cur = static_cast<int>(end_idx); cur >= 0; cur = prev[static_cast<std::size_t>(cur)]) {
      if (!keep[static_cast<std::size_t>(cur)]) {
        any_unclaimed = true;
      }
    }
    if (!any_unclaimed) {
      continue;
    }

    std::size_t members = 0;
    for (int cur = static_cast<int>(end_idx); cur >= 0; cur = prev[static_cast<std::size_t>(cur)]) {
      const auto ci = static_cast<std::size_t>(cur);
      if (!keep[ci]) {
        keep[ci] = 1;
        ++members;
      }
    }
    if (members > 1) {
      ++approx_chains;
      total_gap_tokens += chain_gap[end_idx];
    }
  }

  std::vector<MatchRegion> accepted;
  for (std::size_t i = 0; i < count; ++i) {
    if (keep[i]) {
      accepted.push_back(anchors[i]);
    }
  }

  sort_and_dedup_regions(accepted);
  return compute_pair_metrics(std::move(accepted), tokens_a.size(), tokens_b.size(),
                              starter_mask_a, starter_mask_b, approx_chains, total_gap_tokens);
}

}  // namespace mila
