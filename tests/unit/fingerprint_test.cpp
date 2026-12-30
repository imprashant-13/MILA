#include "mila/pipeline.hpp"

#include <gtest/gtest.h>

TEST(Fingerprint, RollingMatchesNaiveAndBaselineAndHandlesBounds) {
  constexpr std::uint64_t kRollingBase = 0x9e3779b185ebca87ULL;

  std::vector<mila::NormalizedToken> tokens;
  for (int i = 0; i < 250; ++i) {
    tokens.push_back({mila::TokenKind::Identifier, "v" + std::to_string(i % 17), "", 0, 0, 0, 0});
  }

  for (std::size_t k : {std::size_t{1}, std::size_t{10}, std::size_t{250}, std::size_t{251}}) {
    const auto fingerprints = mila::build_fingerprints(tokens, k);
    ASSERT_EQ(fingerprints.size(), k <= tokens.size() ? tokens.size() - k + 1 : 0);

    for (std::size_t start = 0; start < fingerprints.size(); ++start) {
      std::uint64_t naive_hash = 0;
      for (std::size_t offset = 0; offset < k; ++offset) {
        const auto& tok = tokens[start + offset];
        naive_hash = naive_hash * kRollingBase + mila::token_hash(tok.kind, tok.normalized);
      }
      EXPECT_EQ(fingerprints[start].start, start);
      EXPECT_EQ(fingerprints[start].hash, naive_hash);
    }

    const auto matched = mila::compare_fingerprinted(tokens, tokens, k);
    const auto baseline = mila::compare_baseline(tokens, tokens, k);
    EXPECT_EQ(matched.regions.size(), baseline.regions.size());
    EXPECT_DOUBLE_EQ(matched.similarity, baseline.similarity);
  }
}

TEST(Fingerprint, HashIncludesKindAndRejectsZero) {
  EXPECT_NE(mila::token_hash(mila::TokenKind::Identifier, "x"),
            mila::token_hash(mila::TokenKind::Keyword, "x"));
  EXPECT_THROW(mila::build_fingerprints({}, 0), std::invalid_argument);
}

TEST(Fingerprint, ForcedCollisionIsVerifiedAgainstTokens) {
  const std::vector<mila::NormalizedToken> a{
      {mila::TokenKind::Identifier, "x", "", 0, 0, 0, 0},
  };
  const std::vector<mila::NormalizedToken> b{
      {mila::TokenKind::Identifier, "y", "", 0, 0, 0, 0},
  };

  const auto metrics = mila::compare_fingerprinted(a, b, {{42, 0}}, {{42, 0}}, 1);
  EXPECT_TRUE(metrics.regions.empty());
}
