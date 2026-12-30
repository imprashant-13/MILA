#include "mila/pipeline.hpp"

#include <gtest/gtest.h>
#include <cmath>

namespace {

std::vector<mila::NormalizedToken> make_tokens(std::size_t count) {
  std::vector<mila::NormalizedToken> tokens;
  tokens.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    tokens.push_back({mila::TokenKind::Identifier, "ID", "x", 1, static_cast<unsigned>(i + 1), 0, 0});
  }
  return tokens;
}

}  // namespace

TEST(Adversarial, RepetitiveExactMatchesStaySingleAndExact) {
  const auto tokens_a = make_tokens(500);
  const auto tokens_b = make_tokens(500);

  for (const auto k : {10u, 15u}) {
    const auto exact = mila::compare_fingerprinted(
        tokens_a, tokens_b, k, mila::NormalizationMode::LocalConsistent);
    EXPECT_DOUBLE_EQ(exact.coverage_a, 1.0);
    EXPECT_DOUBLE_EQ(exact.coverage_b, 1.0);
    EXPECT_DOUBLE_EQ(exact.similarity, 1.0);
    EXPECT_EQ(exact.regions.size(), 1u);

    const auto approximate = mila::compare_approximate(
        tokens_a, tokens_b, k, 6, mila::NormalizationMode::LocalConsistent);
    EXPECT_DOUBLE_EQ(approximate.coverage_a, 1.0);
    EXPECT_DOUBLE_EQ(approximate.coverage_b, 1.0);
    EXPECT_DOUBLE_EQ(approximate.similarity, 1.0);
    EXPECT_EQ(approximate.regions.size(), 1u);
  }

  const auto short_a = make_tokens(80);
  const auto short_b = make_tokens(80);
  EXPECT_EQ(mila::compare_fingerprinted(short_a, short_b, 10).regions.size(), 1u);
  EXPECT_EQ(mila::compare_fingerprinted(short_a, short_b, 10).regions.size(),
            mila::compare_baseline(short_a, short_b, 10).regions.size());
}

TEST(Adversarial, AsymmetricContainment) {
  auto tokens_a = make_tokens(20);
  auto tokens_b = make_tokens(80);

  for (std::size_t i = 0; i < tokens_a.size(); ++i) {
    tokens_a[i].normalized = "T" + std::to_string(i);
    tokens_b[i].normalized = tokens_a[i].normalized;
  }
  for (std::size_t i = 20; i < tokens_b.size(); ++i) {
    tokens_b[i].normalized = "P" + std::to_string(i);
  }

  const auto metrics = mila::compare_fingerprinted(tokens_a, tokens_b, 4);
  EXPECT_DOUBLE_EQ(metrics.coverage_a, 1.0);
  EXPECT_DOUBLE_EQ(metrics.coverage_b, 0.25);
  EXPECT_DOUBLE_EQ(metrics.max_containment, 1.0);
  EXPECT_NEAR(metrics.similarity, 0.4, 1e-12);
}

TEST(Adversarial, AllStarterMasksHaveFiniteZeroCoverage) {
  const auto tokens_a = make_tokens(30);
  const auto tokens_b = make_tokens(40);
  const std::vector<std::uint8_t> mask_a(tokens_a.size(), 1);
  const std::vector<std::uint8_t> mask_b(tokens_b.size(), 1);

  const auto metrics = mila::compare_fingerprinted(
      tokens_a, tokens_b, 10, mila::NormalizationMode::LocalConsistent, &mask_a, &mask_b);
  EXPECT_TRUE(metrics.regions.empty());
  EXPECT_TRUE(std::isfinite(metrics.similarity));
  EXPECT_DOUBLE_EQ(metrics.similarity, 0.0);
}
