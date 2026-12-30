#include "mila/pipeline.hpp"

#include <gtest/gtest.h>

#include <vector>

namespace {

mila::Token tok(mila::TokenKind kind, std::string spelling) {
  return {kind, std::move(spelling), 1, 1, 0, 0};
}

}  // namespace

TEST(Pipeline, NormalizesIdentifiersPerFileAndScoresSymmetrically) {
  const std::vector<mila::Token> tokens{
      tok(mila::TokenKind::Identifier, "x"),
      tok(mila::TokenKind::Keyword, "int"),
      tok(mila::TokenKind::Identifier, "x"),
      tok(mila::TokenKind::Identifier, "y"),
  };

  const auto consistent = mila::normalize_tokens(tokens, mila::NormalizationMode::Consistent);
  ASSERT_EQ(consistent.size(), 4u);
  EXPECT_EQ(consistent[0].normalized, "VAR_1");
  EXPECT_EQ(consistent[1].normalized, "int");
  EXPECT_EQ(consistent[2].normalized, "VAR_1");
  EXPECT_EQ(consistent[3].normalized, "VAR_2");

  const auto structural = mila::normalize_tokens(tokens, mila::NormalizationMode::Structural);
  EXPECT_EQ(structural[0].normalized, "ID");
  EXPECT_EQ(structural[3].normalized, "ID");
  EXPECT_EQ(structural[3].original, "y");

  EXPECT_DOUBLE_EQ(mila::symmetric_similarity(0.5, 0.5), 0.5);
  EXPECT_DOUBLE_EQ(mila::symmetric_similarity(1.0, 0.5), 2.0 / 3.0);
  EXPECT_DOUBLE_EQ(mila::symmetric_similarity(0.0, 0.0), 0.0);
}

TEST(Pipeline, LocalConsistentMatchesEmbeddedRenamedFunction) {
  const std::vector<mila::Token> copied_a{
      tok(mila::TokenKind::Keyword, "int"),
      tok(mila::TokenKind::Identifier, "sum"),
      tok(mila::TokenKind::Punctuator, "("),
      tok(mila::TokenKind::Keyword, "int"),
      tok(mila::TokenKind::Identifier, "arr"),
      tok(mila::TokenKind::Punctuator, ","),
      tok(mila::TokenKind::Keyword, "int"),
      tok(mila::TokenKind::Identifier, "n"),
      tok(mila::TokenKind::Punctuator, ")"),
      tok(mila::TokenKind::Punctuator, "{"),
      tok(mila::TokenKind::Keyword, "return"),
      tok(mila::TokenKind::Identifier, "arr"),
      tok(mila::TokenKind::Punctuator, "+"),
      tok(mila::TokenKind::Identifier, "n"),
      tok(mila::TokenKind::Punctuator, ";"),
      tok(mila::TokenKind::Punctuator, "}"),
  };

  // Prepend unrelated code that shifts global VAR_i indices, and rename every identifier.
  std::vector<mila::Token> doc_b{
      tok(mila::TokenKind::Keyword, "int"),
      tok(mila::TokenKind::Identifier, "extra_1"),
      tok(mila::TokenKind::Punctuator, "="),
      tok(mila::TokenKind::Identifier, "extra_2"),
      tok(mila::TokenKind::Punctuator, ";"),
      tok(mila::TokenKind::Keyword, "int"),
      tok(mila::TokenKind::Identifier, "total"),
      tok(mila::TokenKind::Punctuator, "("),
      tok(mila::TokenKind::Keyword, "int"),
      tok(mila::TokenKind::Identifier, "buf"),
      tok(mila::TokenKind::Punctuator, ","),
      tok(mila::TokenKind::Keyword, "int"),
      tok(mila::TokenKind::Identifier, "len"),
      tok(mila::TokenKind::Punctuator, ")"),
      tok(mila::TokenKind::Punctuator, "{"),
      tok(mila::TokenKind::Keyword, "return"),
      tok(mila::TokenKind::Identifier, "buf"),
      tok(mila::TokenKind::Punctuator, "+"),
      tok(mila::TokenKind::Identifier, "len"),
      tok(mila::TokenKind::Punctuator, ";"),
      tok(mila::TokenKind::Punctuator, "}"),
  };

  // Global VAR_i misses the embedded renamed function; LocalConsistent catches all 16 tokens.
  const auto cons_a = mila::normalize_tokens(copied_a, mila::NormalizationMode::Consistent);
  const auto cons_b = mila::normalize_tokens(doc_b, mila::NormalizationMode::Consistent);
  const auto cons_res = mila::compare_fingerprinted(cons_a, cons_b, 8, mila::NormalizationMode::Consistent);
  EXPECT_TRUE(cons_res.regions.empty());

  const auto local_a = mila::normalize_tokens(copied_a, mila::NormalizationMode::LocalConsistent);
  const auto local_b = mila::normalize_tokens(doc_b, mila::NormalizationMode::LocalConsistent);
  const auto local_res = mila::compare_fingerprinted(local_a, local_b, 8, mila::NormalizationMode::LocalConsistent);
  ASSERT_EQ(local_res.regions.size(), 1u);
  EXPECT_EQ(local_res.longest_region, 16u);
  EXPECT_DOUBLE_EQ(local_res.coverage_a, 1.0);
}

TEST(Pipeline, LocalConsistentRejectsInconsistentIdentifierMapping) {
  const std::vector<mila::Token> expr_a{
      tok(mila::TokenKind::Identifier, "a"),
      tok(mila::TokenKind::Punctuator, "="),
      tok(mila::TokenKind::Identifier, "b"),
      tok(mila::TokenKind::Punctuator, "+"),
      tok(mila::TokenKind::Identifier, "c"),
      tok(mila::TokenKind::Punctuator, ";"),
  };
  const std::vector<mila::Token> expr_b{
      tok(mila::TokenKind::Identifier, "x"),
      tok(mila::TokenKind::Punctuator, "="),
      tok(mila::TokenKind::Identifier, "x"),
      tok(mila::TokenKind::Punctuator, "+"),
      tok(mila::TokenKind::Identifier, "x"),
      tok(mila::TokenKind::Punctuator, ";"),
  };

  // Structural accepts it, but LocalConsistent rejects it because x cannot map to a, b, and c.
  const auto struct_a = mila::normalize_tokens(expr_a, mila::NormalizationMode::Structural);
  const auto struct_b = mila::normalize_tokens(expr_b, mila::NormalizationMode::Structural);
  EXPECT_FALSE(mila::compare_fingerprinted(struct_a, struct_b, 6, mila::NormalizationMode::Structural).regions.empty());
  EXPECT_TRUE(mila::compare_fingerprinted(struct_a, struct_b, 6, mila::NormalizationMode::LocalConsistent).regions.empty());
}

TEST(Pipeline, StarterFilterExcludesBoilerplateOnly) {
  const std::vector<mila::Token> starter{
      tok(mila::TokenKind::Keyword, "struct"),
      tok(mila::TokenKind::Identifier, "Box"),
      tok(mila::TokenKind::Punctuator, "{"),
      tok(mila::TokenKind::Keyword, "int"),
      tok(mila::TokenKind::Identifier, "v"),
      tok(mila::TokenKind::Punctuator, ";"),
      tok(mila::TokenKind::Punctuator, "}"),
      tok(mila::TokenKind::Punctuator, ";"),
  };

  auto sub_a = starter;
  auto sub_b = starter;
  for (const char* name : {"foo", "bar", "baz"}) {
    sub_a.push_back(tok(mila::TokenKind::Identifier, name));
  }
  for (const char* name : {"one", "two", "three"}) {
    sub_b.push_back(tok(mila::TokenKind::Identifier, name));
  }

  const auto mode = mila::NormalizationMode::LocalConsistent;
  const auto s_norm = mila::normalize_tokens(starter, mode);
  const auto a_norm = mila::normalize_tokens(sub_a, mode);
  const auto b_norm = mila::normalize_tokens(sub_b, mode);

  const auto filter = mila::build_starter_filter({s_norm}, 6);
  const auto fp_a = mila::build_fingerprints(a_norm, 6);
  const auto fp_b = mila::build_fingerprints(b_norm, 6);
  const auto mask_a = mila::build_starter_mask(filter, a_norm, fp_a);
  const auto mask_b = mila::build_starter_mask(filter, b_norm, fp_b);

  const auto without_filter = mila::compare_fingerprinted(a_norm, b_norm, fp_a, fp_b, 6, mode);
  EXPECT_GT(without_filter.similarity, 0.0);

  const auto with_filter = mila::compare_fingerprinted(a_norm, b_norm, fp_a, fp_b, 6, mode, &mask_a, &mask_b);
  EXPECT_TRUE(with_filter.regions.empty());
  EXPECT_DOUBLE_EQ(with_filter.similarity, 0.0);
  EXPECT_EQ(with_filter.excluded_tokens_a, 8u);
}

TEST(Pipeline, ApproximateModeChainsFragmentedCopyWithoutCountingGaps) {
  const std::vector<mila::Token> orig{
      tok(mila::TokenKind::Keyword, "int"), tok(mila::TokenKind::Identifier, "a"),
      tok(mila::TokenKind::Punctuator, "="), tok(mila::TokenKind::Literal, "1"),
      tok(mila::TokenKind::Punctuator, ";"),
      tok(mila::TokenKind::Keyword, "int"), tok(mila::TokenKind::Identifier, "b"),
      tok(mila::TokenKind::Punctuator, "="), tok(mila::TokenKind::Literal, "2"),
      tok(mila::TokenKind::Punctuator, ";"),
      tok(mila::TokenKind::Keyword, "return"), tok(mila::TokenKind::Identifier, "a"),
      tok(mila::TokenKind::Punctuator, "+"), tok(mila::TokenKind::Identifier, "b"),
      tok(mila::TokenKind::Punctuator, ";"),
  };

  auto modified = orig;
  modified[5] = tok(mila::TokenKind::Keyword, "long");  // splits 15 tokens into 5 + 9 (both < k=10)

  const auto mode = mila::NormalizationMode::LocalConsistent;
  const auto a = mila::normalize_tokens(orig, mode);
  const auto b = mila::normalize_tokens(modified, mode);

  const auto exact = mila::compare_fingerprinted(a, b, 10, mode);
  EXPECT_TRUE(exact.regions.empty());

  const auto approx = mila::compare_approximate(a, b, 10, 4, mode);
  EXPECT_FALSE(approx.regions.empty());
  EXPECT_GE(approx.approx_chains, 1u);
  EXPECT_EQ(approx.gap_tokens, 1u);
  // Coverage counts verified tokens only (14/15), never the modified gap token.
  EXPECT_NEAR(approx.coverage_a, 14.0 / 15.0, 1e-9);
}
