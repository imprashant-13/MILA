#include "mila/pipeline.hpp"
#include "mila/thread_pool.hpp"
#include "mila/tokenizer.hpp"

#include <sys/resource.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

double peak_rss_mib() {
  struct rusage usage{};
  if (getrusage(RUSAGE_SELF, &usage) != 0) {
    return 0.0;
  }
  return static_cast<double>(usage.ru_maxrss) / 1024.0;
}

std::vector<mila::Token> make_synthetic_tokens(std::mt19937_64& rng,
                                               std::size_t length,
                                               const std::vector<mila::Token>& shared_block,
                                               bool include_shared) {
  static const std::vector<std::string> kKeywords{"int", "for", "if", "else", "return", "while", "const"};
  static const std::vector<std::string> kPunct{"(", ")", "{", "}", ";", "=", "+", "-", "<", ">", ","};
  std::uniform_int_distribution<int> kind_dist(0, 9);
  std::uniform_int_distribution<std::size_t> kw_dist(0, kKeywords.size() - 1);
  std::uniform_int_distribution<std::size_t> p_dist(0, kPunct.size() - 1);
  std::uniform_int_distribution<int> id_dist(0, 29);

  std::vector<mila::Token> tokens;
  tokens.reserve(length + shared_block.size());

  const std::size_t insert_at = length / 2;
  for (std::size_t i = 0; i < length; ++i) {
    if (include_shared && i == insert_at) {
      tokens.insert(tokens.end(), shared_block.begin(), shared_block.end());
    }
    const int roll = kind_dist(rng);
    if (roll < 4) {
      tokens.push_back({mila::TokenKind::Identifier, "id_" + std::to_string(id_dist(rng)), 1, 1, 0, 0});
    } else if (roll < 7) {
      tokens.push_back({mila::TokenKind::Keyword, kKeywords[kw_dist(rng)], 1, 1, 0, 0});
    } else if (roll < 9) {
      tokens.push_back({mila::TokenKind::Punctuator, kPunct[p_dist(rng)], 1, 1, 0, 0});
    } else {
      tokens.push_back({mila::TokenKind::Literal, std::to_string(id_dist(rng)), 1, 1, 0, 0});
    }
  }
  return tokens;
}

void bench_compare(std::size_t n_current,
                   std::size_t n_historical,
                   std::size_t tokens_per_file,
                   std::size_t kgram_size,
                   mila::NormalizationMode norm,
                   mila::MatchMode mode,
                   const std::vector<std::size_t>& thread_counts) {
  std::mt19937_64 rng(0xC0FFEE2026ULL);
  const std::vector<mila::Token> shared = make_synthetic_tokens(rng, 32, {}, false);

  struct Entry {
    bool historical = false;
    std::vector<mila::NormalizedToken> tokens;
    std::vector<mila::Fingerprint> fp;
  };

  std::vector<Entry> docs;
  docs.reserve(n_current + n_historical);
  for (std::size_t i = 0; i < n_current; ++i) {
    auto norm_tokens = mila::normalize_tokens(make_synthetic_tokens(rng, tokens_per_file, shared, i % 10 == 0), norm);
    auto fp = mila::build_fingerprints(norm_tokens, kgram_size);
    docs.push_back({false, std::move(norm_tokens), std::move(fp)});
  }
  for (std::size_t j = 0; j < n_historical; ++j) {
    auto norm_tokens = mila::normalize_tokens(make_synthetic_tokens(rng, tokens_per_file, shared, j % 8 == 0), norm);
    auto fp = mila::build_fingerprints(norm_tokens, kgram_size);
    docs.push_back({true, std::move(norm_tokens), std::move(fp)});
  }

  const std::size_t total_pairs = n_current * (n_current - 1) / 2 + n_current * n_historical;
  std::cout << "\nCompare benchmark: current=" << n_current << " historical=" << n_historical
            << " pairs=" << total_pairs << " tokens/file~" << tokens_per_file
            << " k=" << kgram_size << " norm=" << mila::to_string(norm)
            << " mode=" << mila::to_string(mode) << "\n";
  std::cout << "| Threads | Compare (ms) | Pairs/s | Matches | Peak RSS (MiB) |\n";
  std::cout << "|---:|---:|---:|---:|---:|\n";

  for (std::size_t threads : thread_counts) {
    std::atomic<std::size_t> next_row{0};
    std::atomic<std::size_t> matches{0};

    const auto start = Clock::now();
    auto worker = [&] {
      std::size_t local_matches = 0;
      for (;;) {
        const std::size_t i = next_row.fetch_add(1, std::memory_order_relaxed);
        if (i >= docs.size()) {
          break;
        }
        if (docs[i].historical) {
          continue;
        }
        for (std::size_t j = i + 1; j < docs.size(); ++j) {
          const auto m = mode == mila::MatchMode::Exact
              ? mila::compare_fingerprinted(docs[i].tokens, docs[j].tokens,
                                            docs[i].fp, docs[j].fp, kgram_size, norm)
              : mila::compare_approximate(docs[i].tokens, docs[j].tokens,
                                          kgram_size, 6, norm);
          if (!m.regions.empty()) {
            ++local_matches;
          }
        }
      }
      matches.fetch_add(local_matches, std::memory_order_relaxed);
    };

    if (threads <= 1) {
      worker();
    } else {
      mila::ThreadPool pool(threads);
      std::vector<std::future<void>> futures;
      for (std::size_t w = 0; w < threads; ++w) {
        futures.push_back(pool.submit(worker));
      }
      for (auto& f : futures) {
        f.get();
      }
    }

    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    std::cout << std::fixed << std::setprecision(1)
              << "| " << threads << " | " << ms << " | "
              << (static_cast<double>(total_pairs) / (ms / 1000.0)) << " | "
              << matches.load() << " | " << peak_rss_mib() << " |\n";
  }
}

void bench_tokenize(const std::filesystem::path& dir, const std::vector<std::size_t>& thread_counts) {
  std::vector<std::filesystem::path> files;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(dir)) {
    if (entry.is_regular_file() && entry.path().extension() == ".cpp") {
      files.push_back(entry.path());
    }
  }
  if (files.empty()) {
    return;
  }

  // Warm up once before measuring threads.
  (void)mila::tokenize_file(files[0]);

  std::cout << "\nTokenize benchmark: files=" << files.size() << " dir=" << dir.string() << "\n";
  std::cout << "| Threads | Tokenize (ms) | Files/s | Total tokens | Peak RSS (MiB) |\n";
  std::cout << "|---:|---:|---:|---:|---:|\n";

  for (std::size_t threads : thread_counts) {
    std::atomic<std::size_t> next_idx{0};
    std::atomic<std::size_t> total_tokens{0};

    const auto start = Clock::now();
    auto worker = [&] {
      std::size_t local_tokens = 0;
      for (;;) {
        const std::size_t i = next_idx.fetch_add(1, std::memory_order_relaxed);
        if (i >= files.size()) {
          break;
        }
        const auto res = mila::tokenize_file(files[i]);
        if (res.ok) {
          local_tokens += res.tokens.size();
        }
      }
      total_tokens.fetch_add(local_tokens, std::memory_order_relaxed);
    };

    if (threads <= 1) {
      worker();
    } else {
      mila::ThreadPool pool(threads);
      std::vector<std::future<void>> futures;
      for (std::size_t w = 0; w < threads; ++w) {
        futures.push_back(pool.submit(worker));
      }
      for (auto& f : futures) {
        f.get();
      }
    }

    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    std::cout << std::fixed << std::setprecision(1)
              << "| " << threads << " | " << ms << " | "
              << (static_cast<double>(files.size()) / (ms / 1000.0)) << " | "
              << total_tokens.load() << " | " << peak_rss_mib() << " |\n";
  }
}

}  // namespace

int main(int argc, char** argv) {
  const std::vector<std::size_t> threads{1, 2, 4, 8};

  if (argc > 1) {
    bench_tokenize(argv[1], threads);
  }

  bench_compare(100, 30, 220, 10, mila::NormalizationMode::LocalConsistent, mila::MatchMode::Exact, threads);
  bench_compare(200, 50, 220, 10, mila::NormalizationMode::LocalConsistent, mila::MatchMode::Exact, threads);
  bench_compare(100, 30, 220, 10, mila::NormalizationMode::LocalConsistent, mila::MatchMode::Approximate, threads);
  return 0;
}
