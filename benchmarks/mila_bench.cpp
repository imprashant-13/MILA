#include "mila/pipeline.hpp"
#include "mila/thread_pool.hpp"
#include "mila/tokenizer.hpp"

#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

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


bool run_child_workload(const char* executable, int workload, std::size_t threads, double& rss_mib) {
  const pid_t pid = fork();
  if (pid == 0) {
    const std::string workload_arg = std::to_string(workload);
    const std::string threads_arg = std::to_string(threads);
    execl(executable, executable, "--run-one", workload_arg.c_str(), threads_arg.c_str(), nullptr);
    _exit(127);
  }
  if (pid < 0) {
    return false;
  }

  struct rusage usage{};
  int status = 0;
  if (wait4(pid, &status, 0, &usage) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    return false;
  }
  rss_mib = static_cast<double>(usage.ru_maxrss) / 1024.0;
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 4 && std::string(argv[1]) == "--run-one") {
    const int workload = std::stoi(argv[2]);
    const auto threads = static_cast<std::size_t>(std::stoul(argv[3]));

    if (workload == 3) {
      std::vector<mila::Token> raw;
      raw.reserve(2500);
      for (int i = 0; i < 500; ++i) {
        raw.push_back({mila::TokenKind::Keyword, "int"});
        raw.push_back({mila::TokenKind::Identifier, "x"});
        raw.push_back({mila::TokenKind::Punctuator, "="});
        raw.push_back({mila::TokenKind::Literal, "0"});
        raw.push_back({mila::TokenKind::Punctuator, ";"});
      }

      const auto tokens = mila::normalize_tokens(raw, mila::NormalizationMode::LocalConsistent);
      const auto begin = Clock::now();
      const auto metrics = mila::compare_fingerprinted(
          tokens, tokens, 10, mila::NormalizationMode::LocalConsistent);
      const double elapsed_ms =
          std::chrono::duration<double, std::milli>(Clock::now() - begin).count();

      std::cout << "adversarial_500x_ms=" << elapsed_ms
                << " regions=" << metrics.regions.size() << '\n';
      return 0;
    }

    if (workload == 0) {
      bench_compare(100, 30, 220, 10, mila::NormalizationMode::LocalConsistent,
                    mila::MatchMode::Exact, {threads});
    } else if (workload == 1) {
      bench_compare(200, 50, 220, 10, mila::NormalizationMode::LocalConsistent,
                    mila::MatchMode::Exact, {threads});
    } else {
      bench_compare(100, 30, 220, 10, mila::NormalizationMode::LocalConsistent,
                    mila::MatchMode::Approximate, {threads});
    }
    return 0;
  }

  for (int workload = 0; workload < 3; ++workload) {
    for (std::size_t threads : {1u, 2u, 4u, 8u}) {
      double rss_mib = 0.0;
      if (!run_child_workload(argv[0], workload, threads, rss_mib)) {
        return 1;
      }
      std::cout << "child workload=" << workload << " threads=" << threads
                << " peak_rss_mib=" << rss_mib << '\n';
    }
  }

  double adversarial_rss_mib = 0.0;
  if (!run_child_workload(argv[0], 3, 1, adversarial_rss_mib)) {
    return 1;
  }
  std::cout << "adversarial_peak_rss_mib=" << adversarial_rss_mib << '\n';
  return 0;
}
