#include "mila/pipeline.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace {

std::vector<mila::Token> make_random_tokens(std::mt19937_64& rng,
                                            std::size_t length,
                                            int alphabet_size,
                                            int id_offset = 0) {
  std::uniform_int_distribution<int> id_dist(id_offset, id_offset + alphabet_size - 1);
  std::uniform_int_distribution<int> kind_dist(0, 3);

  std::vector<mila::Token> tokens;
  tokens.reserve(length);
  for (std::size_t i = 0; i < length; ++i) {
    const int k = kind_dist(rng);
    const int v = id_dist(rng);
    if (k < 2) {
      tokens.push_back({mila::TokenKind::Identifier, "id_" + std::to_string(v), 1, static_cast<unsigned>(i + 1), 0, 0});
    } else if (k == 2) {
      tokens.push_back({mila::TokenKind::Keyword, v % 2 == 0 ? "if" : "for", 1, static_cast<unsigned>(i + 1), 0, 0});
    } else {
      tokens.push_back({mila::TokenKind::Punctuator, v % 2 == 0 ? ";" : "+", 1, static_cast<unsigned>(i + 1), 0, 0});
    }
  }
  return tokens;
}

void assert_metrics_equal(const mila::PairMetrics& actual,
                          const mila::PairMetrics& expected,
                          const std::string& context) {
  // Full-coverage early exit may stop once both sides reach 100% coverage, leaving a subset of regions.
  if (actual.coverage_a < 1.0 || actual.coverage_b < 1.0) {
    ASSERT_EQ(actual.regions.size(), expected.regions.size()) << context;
    for (std::size_t i = 0; i < actual.regions.size(); ++i) {
      EXPECT_EQ(actual.regions[i].start_a, expected.regions[i].start_a) << context << " region " << i;
      EXPECT_EQ(actual.regions[i].end_a, expected.regions[i].end_a) << context << " region " << i;
      EXPECT_EQ(actual.regions[i].start_b, expected.regions[i].start_b) << context << " region " << i;
      EXPECT_EQ(actual.regions[i].end_b, expected.regions[i].end_b) << context << " region " << i;
    }
    EXPECT_EQ(actual.longest_region, expected.longest_region) << context;
  } else {
    EXPECT_LE(actual.regions.size(), expected.regions.size()) << context;
    EXPECT_LE(actual.longest_region, expected.longest_region) << context;
    for (const auto& r : actual.regions) {
      const bool found = std::any_of(expected.regions.begin(), expected.regions.end(),
                                     [&](const mila::MatchRegion& e) {
                                       return e.start_a == r.start_a && e.end_a == r.end_a &&
                                              e.start_b == r.start_b && e.end_b == r.end_b;
                                     });
      EXPECT_TRUE(found) << context << " region not in baseline: [" << r.start_a << "," << r.end_a
                         << ") -> [" << r.start_b << "," << r.end_b << ")";
    }
  }
  EXPECT_DOUBLE_EQ(actual.coverage_a, expected.coverage_a) << context;
  EXPECT_DOUBLE_EQ(actual.coverage_b, expected.coverage_b) << context;
  EXPECT_DOUBLE_EQ(actual.similarity, expected.similarity) << context;
}

}  // namespace

TEST(Differential, MatchesBaselineOnRepeatedTokensAndOverlaps) {
  std::mt19937_64 rng(0x4D494C412026ULL);

  const std::vector<mila::NormalizationMode> modes{
      mila::NormalizationMode::Consistent,
      mila::NormalizationMode::Structural,
      mila::NormalizationMode::LocalConsistent,
  };
  const std::vector<std::size_t> ks{1, 2, 3, 5, 10};

  for (int trial = 0; trial < 80; ++trial) {
    std::uniform_int_distribution<std::size_t> len_dist(0, 60);
    // Tiny alphabet forces dense repeated k-grams and overlapping matches.
    const auto raw_a = make_random_tokens(rng, len_dist(rng), 3);
    const auto raw_b = make_random_tokens(rng, len_dist(rng), 3);

    for (auto mode : modes) {
      const auto norm_a = mila::normalize_tokens(raw_a, mode);
      const auto norm_b = mila::normalize_tokens(raw_b, mode);

      for (std::size_t k : ks) {
        const auto got = mila::compare_fingerprinted(norm_a, norm_b, k, mode);
        const auto expected = mila::compare_baseline(norm_a, norm_b, k, mode);
        assert_metrics_equal(got, expected,
                             "trial=" + std::to_string(trial) +
                                 " mode=" + mila::to_string(mode) +
                                 " k=" + std::to_string(k));
        EXPECT_LE(got.coverage_a, 1.0);
        EXPECT_LE(got.coverage_b, 1.0);
      }
    }
  }
}

TEST(Differential, MatchesBaselineOnUnrelatedAndSmallEdits) {
  std::mt19937_64 rng(0xBAD5EED99ULL);

  // Unrelated sequences using disjoint identifier ranges.
  for (int trial = 0; trial < 30; ++trial) {
    const auto raw_a = make_random_tokens(rng, 45, 5, 0);
    const auto raw_b = make_random_tokens(rng, 45, 5, 100);

    for (auto mode : {mila::NormalizationMode::Consistent,
                      mila::NormalizationMode::Structural,
                      mila::NormalizationMode::LocalConsistent}) {
      const auto norm_a = mila::normalize_tokens(raw_a, mode);
      const auto norm_b = mila::normalize_tokens(raw_b, mode);
      const auto got = mila::compare_fingerprinted(norm_a, norm_b, 5, mode);
      const auto expected = mila::compare_baseline(norm_a, norm_b, 5, mode);
      assert_metrics_equal(got, expected, "unrelated trial=" + std::to_string(trial));
    }
  }

  // Copies with small random edits (substitutions, insertions, deletions).
  for (int trial = 0; trial < 50; ++trial) {
    const auto raw_a = make_random_tokens(rng, 60, 6);
    auto raw_b = raw_a;
    std::uniform_int_distribution<std::size_t> pos_dist(0, raw_b.size() - 1);
    std::uniform_int_distribution<int> op_dist(0, 2);
    for (int edit = 0; edit < 3 && !raw_b.empty(); ++edit) {
      const std::size_t pos = pos_dist(rng) % raw_b.size();
      const int op = op_dist(rng);
      if (op == 0) {
        raw_b[pos].spelling = "edited_" + std::to_string(edit);
        raw_b[pos].kind = mila::TokenKind::Identifier;
      } else if (op == 1) {
        raw_b.insert(raw_b.begin() + static_cast<std::ptrdiff_t>(pos),
                     {mila::TokenKind::Punctuator, ",", 1, 1, 0, 0});
      } else {
        raw_b.erase(raw_b.begin() + static_cast<std::ptrdiff_t>(pos));
      }
    }

    for (auto mode : {mila::NormalizationMode::Consistent,
                      mila::NormalizationMode::Structural,
                      mila::NormalizationMode::LocalConsistent}) {
      const auto norm_a = mila::normalize_tokens(raw_a, mode);
      const auto norm_b = mila::normalize_tokens(raw_b, mode);
      const auto got = mila::compare_fingerprinted(norm_a, norm_b, 6, mode);
      const auto expected = mila::compare_baseline(norm_a, norm_b, 6, mode);
      assert_metrics_equal(got, expected, "edit trial=" + std::to_string(trial));
    }
  }
}

TEST(Differential, MatchesBaselineWithStarterMasks) {
  std::mt19937_64 rng(0x57A17E12ULL);

  for (int trial = 0; trial < 30; ++trial) {
    const auto starter_raw = make_random_tokens(rng, 12, 4);
    auto raw_a = make_random_tokens(rng, 25, 4);
    auto raw_b = make_random_tokens(rng, 25, 4);
    raw_a.insert(raw_a.begin(), starter_raw.begin(), starter_raw.end());
    raw_b.insert(raw_b.begin(), starter_raw.begin(), starter_raw.end());

    const auto mode = mila::NormalizationMode::LocalConsistent;
    const auto starter_norm = mila::normalize_tokens(starter_raw, mode);
    const auto norm_a = mila::normalize_tokens(raw_a, mode);
    const auto norm_b = mila::normalize_tokens(raw_b, mode);

    const auto filter = mila::build_starter_filter({starter_norm}, 4);
    const auto fp_a = mila::build_fingerprints(norm_a, 4);
    const auto fp_b = mila::build_fingerprints(norm_b, 4);
    const auto mask_a = mila::build_starter_mask(filter, norm_a, fp_a);
    const auto mask_b = mila::build_starter_mask(filter, norm_b, fp_b);

    const auto got = mila::compare_fingerprinted(norm_a, norm_b, fp_a, fp_b, 4, mode, &mask_a, &mask_b);
    const auto expected = mila::compare_baseline(norm_a, norm_b, 4, mode, &mask_a, &mask_b);
    assert_metrics_equal(got, expected, "starter trial=" + std::to_string(trial));
  }
}
