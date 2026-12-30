#include "mila/thread_pool.hpp"
#include "mila/tokenizer.hpp"

#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <filesystem>
#include <future>
#include <iostream>
#include <string>
#include <vector>

namespace {

void run_one(const std::filesystem::path& dir, std::size_t threads) {
  std::vector<std::filesystem::path> files;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(dir)) {
    if (entry.is_regular_file() && entry.path().extension() == ".cpp") {
      files.push_back(entry.path());
    }
  }
  std::atomic<std::size_t> next{0};
  auto worker = [&] {
    for (;;) {
      const auto i = next.fetch_add(1, std::memory_order_relaxed);
      if (i >= files.size()) {
        break;
      }
      (void)mila::tokenize_file(files[i]);
    }
  };
  const auto begin = std::chrono::steady_clock::now();
  if (threads == 1) {
    worker();
  } else {
    mila::ThreadPool pool(threads);
    std::vector<std::future<void>> jobs;
    for (std::size_t i = 0; i < threads; ++i) {
      jobs.push_back(pool.submit(worker));
    }
    for (auto& job : jobs) {
      job.get();
    }
  }
  const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
  std::cout << ms;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 4 && std::string(argv[1]) == "--run-one") {
    run_one(argv[2], std::stoul(argv[3]));
    return 0;
  }
  if (argc != 2) {
    std::cerr << "usage: mila_tokenize_bench DIR\n";
    return 2;
  }
  for (std::size_t threads : {1u, 2u, 4u, 8u}) {
    int pipefd[2]{-1, -1};
    if (pipe(pipefd) != 0) {
      std::cerr << "pipe failed: " << errno << '\n';
      return 1;
    }
    const pid_t pid = fork();
    if (pid < 0) {
      std::cerr << "fork failed: " << errno << '\n';
      close(pipefd[0]);
      close(pipefd[1]);
      return 1;
    }
    if (pid == 0) {
      close(pipefd[0]);
      if (dup2(pipefd[1], STDOUT_FILENO) < 0) {
        _exit(126);
      }
      close(pipefd[1]);
      const std::string thread_str = std::to_string(threads);
      execl(argv[0], argv[0], "--run-one", argv[1], thread_str.c_str(), nullptr);
      _exit(127);
    }
    close(pipefd[1]);
    std::string output;
    char buf[128]{};
    for (;;) {
      const ssize_t n = read(pipefd[0], buf, sizeof(buf));
      if (n > 0) {
        output.append(buf, static_cast<std::size_t>(n));
      } else if (n == 0) {
        break;
      } else if (errno != EINTR) {
        close(pipefd[0]);
        std::cerr << "read failed: " << errno << '\n';
        return 1;
      }
    }
    close(pipefd[0]);
    int status = 0;
    struct rusage usage{};
    while (wait4(pid, &status, 0, &usage) < 0) {
      if (errno != EINTR) {
        std::cerr << "wait4 failed: " << errno << '\n';
        return 1;
      }
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
      std::cerr << "child failed for threads=" << threads << '\n';
      return 1;
    }
    std::cout << "threads=" << threads << " tokenize_ms=" << output
              << " peak_rss_mib=" << (static_cast<double>(usage.ru_maxrss) / 1024.0) << '\n';
  }
  return 0;
}
