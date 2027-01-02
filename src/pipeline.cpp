#include "mila/pipeline.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <stdexcept>
#include <tuple>
#include <unordered_map>

namespace mila {
namespace {

constexpr std::uint64_t kRollingBase = 0x9e3779b185ebca87ULL;
constexpr std::size_t kMaxBucketAttempts = 65536;

void require_nonzero_k(std::size_t kgram_size) {
  if (kgram_size == 0) {
    throw std::invalid_argument("k-gram size must be at least 1");
  }
}

std::size_t anchor_kgram_size(std::size_t kgram_size) {
  return kgram_size >= 6 ? std::max<std::size_t>(4, kgram_size / 2) : kgram_size;
}

bool tokens_equal(const NormalizedToken& a, const NormalizedToken& b) {
  return a.kind == b.kind && a.normalized == b.normalized;
}

bool is_masked(const std::vector<std::uint8_t>* mask, std::size_t index) {
  return mask != nullptr && index < mask->size() && (*mask)[index] != 0;
}

auto region_key(const MatchRegion& r) {
  return std::tie(r.start_a, r.end_a, r.start_b, r.end_b);
}

std::uint64_t splitmix64(std::uint64_t v) {
  v ^= v >> 30;
  v *= 0xbf58476d1ce4e5b9ULL;
  v ^= v >> 27;
  v *= 0x94d049bb133111ebULL;
  return v ^ (v >> 31);
}

struct IdBijection {
  std::array<std::pair<std::string_view, std::string_view>, 32> small{};
  std::size_t small_size = 0;
  std::unordered_map<std::string_view, std::string_view> a_to_b;
  std::unordered_map<std::string_view, std::string_view> b_to_a;

  bool try_pair(const NormalizedToken& tok_a, const NormalizedToken& tok_b) {
    if (tok_a.kind != TokenKind::Identifier) return true;
    const std::string_view na = tok_a.original;
    const std::string_view nb = tok_b.original;

    for (std::size_t i = 0; i < small_size; ++i) {
      if (small[i].first == na) return small[i].second == nb;
      if (small[i].second == nb) return false;
    }
    if (small_size < small.size()) {
      small[small_size++] = {na, nb};
      return true;
    }
    if (auto it = a_to_b.find(na); it != a_to_b.end()) return it->second == nb;
    if (b_to_a.contains(nb)) return false;

    a_to_b.emplace(na, nb);
    b_to_a.emplace(nb, na);
    return true;
  }
};

void normalize_regions(std::vector<MatchRegion>& regions) {
  auto sort_dedup = [](std::vector<MatchRegion>& list) {
    std::sort(list.begin(), list.end(),
              [](const MatchRegion& l, const MatchRegion& r) { return region_key(l) < region_key(r); });
    list.erase(std::unique(list.begin(), list.end(),
                           [](const MatchRegion& l, const MatchRegion& r) { return region_key(l) == region_key(r); }),
               list.end());
  };

  sort_dedup(regions);
  std::sort(regions.begin(), regions.end(), [](const MatchRegion& l, const MatchRegion& r) {
    const auto la = l.end_a - l.start_a, ra = r.end_a - r.start_a;
    const auto lb = l.end_b - l.start_b, rb = r.end_b - r.start_b;
    if (la != ra) return la > ra;
    if (lb != rb) return lb > rb;
    return region_key(l) < region_key(r);
  });

  std::vector<MatchRegion> kept;
  for (const auto& r : regions) {
    const bool inside = std::any_of(kept.begin(), kept.end(), [&](const MatchRegion& o) {
      return o.start_a <= r.start_a && r.end_a <= o.end_a &&
             o.start_b <= r.start_b && r.end_b <= o.end_b;
    });
    if (!inside) kept.push_back(r);
  }
  sort_dedup(kept);
  regions = std::move(kept);
}

std::size_t count_masked(const std::vector<std::uint8_t>* mask, std::size_t size) {
  std::size_t total = 0;
  for (std::size_t i = 0; i < size; ++i) total += is_masked(mask, i) ? 1 : 0;
  return total;
}

PairMetrics compute_pair_metrics(std::vector<MatchRegion> regions,
                                 std::size_t size_a,
                                 std::size_t size_b,
                                 const std::vector<std::uint8_t>* mask_a,
                                 const std::vector<std::uint8_t>* mask_b,
                                 std::size_t approx_chains = 0,
                                 std::size_t gap_tokens = 0) {
  PairMetrics result;
  result.regions = std::move(regions);
  result.approx_chains = approx_chains;
  result.gap_tokens = gap_tokens;

  std::vector<std::uint8_t> cov_a(size_a, 0), cov_b(size_b, 0);
  auto mark = [](std::vector<std::uint8_t>& cov, const std::vector<std::uint8_t>* mask,
                 std::size_t begin, std::size_t end) {
    for (std::size_t i = begin; i < end; ++i) {
      if (!is_masked(mask, i)) cov[i] = 1;
    }
  };
  for (const auto& r : result.regions) {
    result.longest_region = std::max(result.longest_region, r.end_a - r.start_a);
    mark(cov_a, mask_a, r.start_a, r.end_a);
    mark(cov_b, mask_b, r.start_b, r.end_b);
  }

  result.excluded_tokens_a = count_masked(mask_a, size_a);
  result.excluded_tokens_b = count_masked(mask_b, size_b);
  const std::size_t comp_a = size_a - result.excluded_tokens_a;
  const std::size_t comp_b = size_b - result.excluded_tokens_b;
  const auto hit_a = static_cast<std::size_t>(std::count(cov_a.begin(), cov_a.end(), std::uint8_t{1}));
  const auto hit_b = static_cast<std::size_t>(std::count(cov_b.begin(), cov_b.end(), std::uint8_t{1}));

  result.coverage_a = comp_a ? static_cast<double>(hit_a) / static_cast<double>(comp_a) : 0.0;
  result.coverage_b = comp_b ? static_cast<double>(hit_b) / static_cast<double>(comp_b) : 0.0;
  result.similarity = symmetric_similarity(result.coverage_a, result.coverage_b);
  result.containment_a = result.coverage_a;
  result.containment_b = result.coverage_b;
  result.max_containment = std::max(result.coverage_a, result.coverage_b);
  return result;
}

bool try_verify_and_extend(const std::vector<NormalizedToken>& a,
                           const std::vector<NormalizedToken>& b,
                           std::size_t sa,
                           std::size_t sb,
                           std::size_t k,
                           NormalizationMode mode,
                           const std::vector<std::uint8_t>* mask_a,
                           const std::vector<std::uint8_t>* mask_b,
                           MatchRegion& out) {
  IdBijection bijection;
  auto match_pos = [&](std::size_t ia, std::size_t ib) {
    return !is_masked(mask_a, ia) && !is_masked(mask_b, ib) &&
           tokens_equal(a[ia], b[ib]) &&
           (mode != NormalizationMode::LocalConsistent || bijection.try_pair(a[ia], b[ib]));
  };

  for (std::size_t off = 0; off < k; ++off) {
    if (is_masked(mask_a, sa + off) || is_masked(mask_b, sb + off) ||
        !tokens_equal(a[sa + off], b[sb + off])) {
      return false;
    }
  }
  if (mode == NormalizationMode::LocalConsistent) {
    for (std::size_t off = 0; off < k; ++off) {
      if (!bijection.try_pair(a[sa + off], b[sb + off])) return false;
    }
  }

  std::size_t ea = sa + k, eb = sb + k;
  while (sa > 0 && sb > 0 && match_pos(sa - 1, sb - 1)) {
    --sa;
    --sb;
  }
  while (ea < a.size() && eb < b.size() && match_pos(ea, eb)) {
    ++ea;
    ++eb;
  }
  out = {sa, ea, sb, eb};
  return true;
}

}  // namespace

std::vector<NormalizedToken> normalize_tokens(const std::vector<Token>& tokens, NormalizationMode mode) {
  std::unordered_map<std::string, std::size_t> ids;
  std::vector<NormalizedToken> out;
  out.reserve(tokens.size());

  for (const auto& t : tokens) {
    std::string norm = t.spelling;
    if (t.kind == TokenKind::Identifier) {
      if (mode == NormalizationMode::Consistent) {
        auto [it, _] = ids.try_emplace(t.spelling, ids.size() + 1);
        norm = "VAR_" + std::to_string(it->second);
      } else {
        norm = "ID";
      }
    }
    out.push_back({t.kind, std::move(norm), t.spelling, t.line, t.column, t.start_offset, t.end_offset});
  }
  return out;
}

std::uint64_t token_hash(TokenKind kind, std::string_view normalized) {
  std::uint64_t hash = 14695981039346656037ULL;
  auto feed = [&hash](std::uint8_t byte) {
    hash = (hash ^ byte) * 1099511628211ULL;
  };
  feed(static_cast<std::uint8_t>(kind));
  const auto len = static_cast<std::uint64_t>(normalized.size());
  for (unsigned s = 0; s < 8; ++s) feed(static_cast<std::uint8_t>(len >> (s * 8)));
  for (unsigned char ch : normalized) feed(ch);
  return splitmix64(hash);
}

std::vector<Fingerprint> build_fingerprints(const std::vector<NormalizedToken>& tokens,
                                            std::size_t kgram_size) {
  require_nonzero_k(kgram_size);
  if (tokens.size() < kgram_size) return {};

  std::vector<std::uint64_t> values;
  values.reserve(tokens.size());
  for (const auto& t : tokens) values.push_back(token_hash(t.kind, t.normalized));

  std::uint64_t high_pow = 1;
  for (std::size_t i = 1; i < kgram_size; ++i) high_pow *= kRollingBase;

  std::uint64_t hash = 0;
  for (std::size_t i = 0; i < kgram_size; ++i) hash = hash * kRollingBase + values[i];

  std::vector<Fingerprint> fps;
  fps.reserve(tokens.size() - kgram_size + 1);
  fps.push_back({hash, 0});
  for (std::size_t s = 1; s + kgram_size <= tokens.size(); ++s) {
    hash = (hash - values[s - 1] * high_pow) * kRollingBase + values[s + kgram_size - 1];
    fps.push_back({hash, s});
  }
  return fps;
}

StarterFilter build_starter_filter(std::vector<std::vector<NormalizedToken>> starter_docs,
                                   std::size_t kgram_size) {
  require_nonzero_k(kgram_size);
  StarterFilter filter{kgram_size, std::move(starter_docs), {}};
  for (std::size_t d = 0; d < filter.documents.size(); ++d) {
    for (const auto& fp : build_fingerprints(filter.documents[d], kgram_size)) {
      filter.index[fp.hash].emplace_back(d, fp.start);
    }
  }
  return filter;
}

std::vector<std::uint8_t> build_starter_mask(const StarterFilter& filter,
                                             const std::vector<NormalizedToken>& tokens,
                                             const std::vector<Fingerprint>& fingerprints) {
  std::vector<std::uint8_t> mask(tokens.size(), 0);
  if (filter.kgram_size == 0 || filter.index.empty()) return mask;

  const std::size_t k = filter.kgram_size;
  for (const auto& fp : fingerprints) {
    const auto found = filter.index.find(fp.hash);
    if (found == filter.index.end() || fp.start + k > tokens.size()) continue;
    for (const auto& [doc_idx, start] : found->second) {
      const auto& doc = filter.documents[doc_idx];
      bool exact = true;
      for (std::size_t off = 0; off < k && exact; ++off) {
        exact = tokens_equal(tokens[fp.start + off], doc[start + off]);
      }
      if (exact) {
        std::fill_n(mask.begin() + static_cast<std::ptrdiff_t>(fp.start), k, std::uint8_t{1});
        break;
      }
    }
  }
  return mask;
}

double symmetric_similarity(double coverage_a, double coverage_b) {
  return (coverage_a <= 0.0 && coverage_b <= 0.0)
             ? 0.0
             : (2.0 * coverage_a * coverage_b) / (coverage_a + coverage_b);
}

PairMetrics compare_baseline(const std::vector<NormalizedToken>& tokens_a,
                             const std::vector<NormalizedToken>& tokens_b,
                             std::size_t kgram_size,
                             NormalizationMode mode,
                             const std::vector<std::uint8_t>* starter_mask_a,
                             const std::vector<std::uint8_t>* starter_mask_b) {
  require_nonzero_k(kgram_size);
  std::unordered_map<std::int64_t, std::size_t> covered_end;
  std::vector<MatchRegion> regions;

  for (std::size_t i = 0; i + kgram_size <= tokens_a.size(); ++i) {
    for (std::size_t j = 0; j + kgram_size <= tokens_b.size(); ++j) {
      const auto diag = static_cast<std::int64_t>(i) - static_cast<std::int64_t>(j);
      if (auto it = covered_end.find(diag); it != covered_end.end() && i < it->second) continue;
      MatchRegion r;
      if (try_verify_and_extend(tokens_a, tokens_b, i, j, kgram_size, mode, starter_mask_a, starter_mask_b, r)) {
        regions.push_back(r);
        covered_end[diag] = r.end_a;
      }
    }
  }
  normalize_regions(regions);
  return compute_pair_metrics(std::move(regions), tokens_a.size(), tokens_b.size(), starter_mask_a, starter_mask_b);
}

PairMetrics compare_fingerprinted(const std::vector<NormalizedToken>& tokens_a,
                                  const std::vector<NormalizedToken>& tokens_b,
                                  const std::vector<Fingerprint>& fp_a,
                                  const std::vector<Fingerprint>& fp_b,
                                  std::size_t kgram_size,
                                  NormalizationMode mode,
                                  const std::vector<std::uint8_t>* starter_mask_a,
                                  const std::vector<std::uint8_t>* starter_mask_b) {
  require_nonzero_k(kgram_size);

  // Index the smaller fingerprint list to minimize hash-table probes.
  const bool swapped = fp_a.size() > fp_b.size();
  const auto& idx_fp = swapped ? fp_a : fp_b;
  const auto& scan_fp = swapped ? fp_b : fp_a;
  const auto& idx_tok = swapped ? tokens_a : tokens_b;
  const auto& scan_tok = swapped ? tokens_b : tokens_a;
  const auto* idx_mask = swapped ? starter_mask_a : starter_mask_b;
  const auto* scan_mask = swapped ? starter_mask_b : starter_mask_a;

  std::unordered_map<std::uint64_t, std::vector<std::size_t>> by_hash;
  for (const auto& fp : idx_fp) by_hash[fp.hash].push_back(fp.start);

  std::unordered_map<std::int64_t, std::size_t> covered_end;
  std::unordered_map<std::uint64_t, std::size_t> attempts_by_hash;
  std::vector<MatchRegion> regions;
  std::vector<std::uint8_t> cov_scan(scan_tok.size(), 0), cov_idx(idx_tok.size(), 0);
  std::size_t rem_scan = scan_tok.size() - count_masked(scan_mask, scan_tok.size());
  std::size_t rem_idx = idx_tok.size() - count_masked(idx_mask, idx_tok.size());
  std::size_t hot_skipped = 0;

  auto update_cov = [](std::vector<std::uint8_t>& cov, const std::vector<std::uint8_t>* mask,
                       std::size_t begin, std::size_t end, std::size_t& remaining) {
    for (std::size_t p = begin; p < end; ++p) {
      if (!is_masked(mask, p) && !cov[p]) {
        cov[p] = 1;
        --remaining;
      }
    }
  };

  for (const auto& fp : scan_fp) {
    if (rem_scan == 0 && rem_idx == 0) break;
    const auto found = by_hash.find(fp.hash);
    if (found == by_hash.end() || fp.start + kgram_size > scan_tok.size()) continue;

    auto& attempts = attempts_by_hash[fp.hash];
    for (const std::size_t j : found->second) {
      if (attempts >= kMaxBucketAttempts) {
        ++hot_skipped;
        break;
      }
      ++attempts;
      if (j + kgram_size > idx_tok.size()) continue;

      const auto diag = static_cast<std::int64_t>(fp.start) - static_cast<std::int64_t>(j);
      if (auto it = covered_end.find(diag); it != covered_end.end() && fp.start < it->second) continue;

      MatchRegion r;
      if (!try_verify_and_extend(scan_tok, idx_tok, fp.start, j, kgram_size, mode, scan_mask, idx_mask, r)) {
        continue;
      }
      regions.push_back(r);
      covered_end[diag] = r.end_a;
      update_cov(cov_scan, scan_mask, r.start_a, r.end_a, rem_scan);
      update_cov(cov_idx, idx_mask, r.start_b, r.end_b, rem_idx);
      if (rem_scan == 0 && rem_idx == 0) break;
    }
  }

  if (swapped) {
    for (auto& r : regions) {
      std::swap(r.start_a, r.start_b);
      std::swap(r.end_a, r.end_b);
    }
  }
  normalize_regions(regions);
  auto result = compute_pair_metrics(std::move(regions), tokens_a.size(), tokens_b.size(),
                                     starter_mask_a, starter_mask_b);
  result.hot_kgrams_skipped = hot_skipped;
  return result;
}

PairMetrics compare_fingerprinted(const std::vector<NormalizedToken>& tokens_a,
                                  const std::vector<NormalizedToken>& tokens_b,
                                  std::size_t kgram_size,
                                  NormalizationMode mode,
                                  const std::vector<std::uint8_t>* starter_mask_a,
                                  const std::vector<std::uint8_t>* starter_mask_b) {
  return compare_fingerprinted(tokens_a, tokens_b, build_fingerprints(tokens_a, kgram_size),
                               build_fingerprints(tokens_b, kgram_size), kgram_size, mode,
                               starter_mask_a, starter_mask_b);
}

PairMetrics compare_approximate(const std::vector<NormalizedToken>& tokens_a,
                                const std::vector<NormalizedToken>& tokens_b,
                                std::size_t kgram_size,
                                std::size_t max_gap,
                                NormalizationMode mode,
                                const std::vector<std::uint8_t>* starter_mask_a,
                                const std::vector<std::uint8_t>* starter_mask_b) {
  require_nonzero_k(kgram_size);
  const std::size_t ak = anchor_kgram_size(kgram_size);
  return compare_approximate(tokens_a, tokens_b, build_fingerprints(tokens_a, ak),
                             build_fingerprints(tokens_b, ak), kgram_size, max_gap,
                             mode, starter_mask_a, starter_mask_b);
}

PairMetrics compare_approximate(const std::vector<NormalizedToken>& tokens_a,
                                const std::vector<NormalizedToken>& tokens_b,
                                const std::vector<Fingerprint>& anchor_fp_a,
                                const std::vector<Fingerprint>& anchor_fp_b,
                                std::size_t kgram_size,
                                std::size_t max_gap,
                                NormalizationMode mode,
                                const std::vector<std::uint8_t>* starter_mask_a,
                                const std::vector<std::uint8_t>* starter_mask_b) {
  require_nonzero_k(kgram_size);
  const auto anchor_metrics = compare_fingerprinted(
      tokens_a, tokens_b, anchor_fp_a, anchor_fp_b, anchor_kgram_size(kgram_size),
      mode, starter_mask_a, starter_mask_b);
  const auto& anchors = anchor_metrics.regions;
  if (anchors.empty()) {
    auto empty = compute_pair_metrics({}, tokens_a.size(), tokens_b.size(), starter_mask_a, starter_mask_b);
    empty.hot_kgrams_skipped = anchor_metrics.hot_kgrams_skipped;
    return empty;
  }

  const std::size_t n = anchors.size();
  std::vector<std::size_t> best_len(n, 0);
  std::vector<int> prev(n, -1);
  std::map<std::pair<std::size_t, std::size_t>, std::size_t> ends;

  for (std::size_t i = 0; i < n; ++i) {
    const std::size_t self_len = anchors[i].end_a - anchors[i].start_a;
    best_len[i] = self_len;
    auto consider = [&](std::size_t p) {
      if (anchors[i].start_a < anchors[p].end_a || anchors[i].start_b < anchors[p].end_b) return;
      if (anchors[i].start_a - anchors[p].end_a > max_gap ||
          anchors[i].start_b - anchors[p].end_b > max_gap) {
        return;
      }
      const auto cand = best_len[p] + self_len;
      if (cand > best_len[i] ||
          (cand == best_len[i] && (prev[i] < 0 || p < static_cast<std::size_t>(prev[i])))) {
        best_len[i] = cand;
        prev[i] = static_cast<int>(p);
      }
    };

    if (max_gap <= 16 || (max_gap < i && max_gap <= i / (max_gap + 1))) {
      for (std::size_t ga = 0; ga <= max_gap && ga <= anchors[i].start_a; ++ga) {
        for (std::size_t gb = 0; gb <= max_gap && gb <= anchors[i].start_b; ++gb) {
          if (auto it = ends.find({anchors[i].start_a - ga, anchors[i].start_b - gb}); it != ends.end()) {
            consider(it->second);
          }
        }
      }
    } else {
      for (std::size_t p = 0; p < i; ++p) consider(p);
    }
    ends[{anchors[i].end_a, anchors[i].end_b}] = i;
  }

  std::vector<std::size_t> order(n);
  for (std::size_t i = 0; i < n; ++i) order[i] = i;
  std::sort(order.begin(), order.end(), [&](std::size_t l, std::size_t r) {
    return best_len[l] != best_len[r] ? best_len[l] > best_len[r] : l < r;
  });

  std::vector<std::uint8_t> keep(n, 0);
  for (const std::size_t end_i : order) {
    if (best_len[end_i] < kgram_size) continue;
    bool unclaimed = false;
    for (int cur = static_cast<int>(end_i); cur >= 0; cur = prev[static_cast<std::size_t>(cur)]) {
      unclaimed |= !keep[static_cast<std::size_t>(cur)];
    }
    if (!unclaimed) continue;
    for (int cur = static_cast<int>(end_i); cur >= 0; cur = prev[static_cast<std::size_t>(cur)]) {
      keep[static_cast<std::size_t>(cur)] = 1;
    }
  }

  std::size_t chains = 0, gap_tokens = 0;
  std::vector<std::size_t> children(n, 0);
  std::vector<MatchRegion> accepted;
  for (std::size_t u = 0; u < n; ++u) {
    if (!keep[u]) continue;
    accepted.push_back(anchors[u]);
    if (prev[u] >= 0) {
      const auto p = static_cast<std::size_t>(prev[u]);
      ++children[p];
      gap_tokens += std::max(anchors[u].start_a - anchors[p].end_a,
                             anchors[u].start_b - anchors[p].end_b);
    }
  }
  for (std::size_t u = 0; u < n; ++u) {
    if (keep[u] && prev[u] < 0 && children[u] > 0) ++chains;
  }

  normalize_regions(accepted);
  auto metrics = compute_pair_metrics(std::move(accepted), tokens_a.size(), tokens_b.size(),
                                      starter_mask_a, starter_mask_b, chains, gap_tokens);
  metrics.hot_kgrams_skipped = anchor_metrics.hot_kgrams_skipped;
  return metrics;
}

}  // namespace mila
