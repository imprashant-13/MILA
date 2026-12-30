#include "mila/thread_pool.hpp"

#include "mila/tokenizer.hpp"

#include <gtest/gtest.h>

TEST(ThreadPool, FuturesAndExceptions) {
  mila::ThreadPool pool(4);

  auto ok_future = pool.submit([] { return 7; });
  EXPECT_EQ(ok_future.get(), 7);

  auto err_future = pool.submit([]() -> int {
    throw std::runtime_error("expected");
  });
  EXPECT_THROW(err_future.get(), std::runtime_error);
}

TEST(ThreadPool, RejectsZeroThreads) {
  EXPECT_THROW(mila::ThreadPool(0), std::invalid_argument);
}

TEST(ThreadPool, ConcurrentTokenizationMatchesSequential) {
  const auto path = std::filesystem::path(MILA_TESTDATA_DIR) / "valid_a.cpp";
  const auto expected = mila::tokenize_file(path);

  mila::ThreadPool pool(8);
  std::vector<std::future<mila::TokenizeResult>> futures;
  for (int i = 0; i < 8; ++i) {
    futures.push_back(pool.submit([path] { return mila::tokenize_file(path); }));
  }

  for (auto& future : futures) {
    const auto got = future.get();
    ASSERT_TRUE(got.ok);
    ASSERT_EQ(got.tokens.size(), expected.tokens.size());
    for (std::size_t i = 0; i < got.tokens.size(); ++i) {
      EXPECT_EQ(got.tokens[i].spelling, expected.tokens[i].spelling);
    }
  }
}
