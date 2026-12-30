#include "mila/analyzer.hpp"
#include "mila/evaluation.hpp"

#include <gtest/gtest.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace {

struct TempDir {
  std::filesystem::path path;

  TempDir() {
    std::string tmpl = (std::filesystem::temp_directory_path() / "mila_cli_XXXXXX").string();
    if (!mkdtemp(tmpl.data())) {
      ADD_FAILURE() << "mkdtemp failed: " << errno;
      return;
    }
    path = tmpl;
  }

  ~TempDir() {
    if (!path.empty()) {
      std::error_code ec;
      std::filesystem::remove_all(path, ec);
    }
  }
};

int run_cli(std::vector<std::string> args) {
  const pid_t pid = fork();
  if (pid == 0) {
    std::vector<char*> argv;
    argv.push_back(const_cast<char*>(MILA_EXECUTABLE));
    for (auto& arg : args) {
      argv.push_back(arg.data());
    }
    argv.push_back(nullptr);
    execv(MILA_EXECUTABLE, argv.data());
    _exit(127);
  }
  if (pid < 0) {
    return -1;
  }

  int status = 0;
  if (waitpid(pid, &status, 0) < 0) {
    return -1;
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128;
}

std::vector<std::pair<std::string, std::string>> snapshot_dir(const std::filesystem::path& root) {
  std::vector<std::pair<std::string, std::string>> files;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
    if (!entry.is_regular_file()) {
      continue;
    }
    std::ifstream input(entry.path(), std::ios::binary);
    std::string content((std::istreambuf_iterator<char>(input)), {});
    files.emplace_back(std::filesystem::relative(entry.path(), root).string(), std::move(content));
  }
  std::sort(files.begin(), files.end());
  return files;
}

std::string read_file_text(const std::filesystem::path& path) {
  std::ifstream input(path);
  return std::string((std::istreambuf_iterator<char>(input)), {});
}

}  // namespace

TEST(Analysis, ThreadCountsProduceIdenticalReports) {
  TempDir temp;
  ASSERT_FALSE(temp.path.empty());

  const auto input_dir = temp.path / "in";
  std::filesystem::create_directories(input_dir);
  {
    std::ofstream file_a(input_dir / "a.cpp");
    file_a << "int f(int x) { return x + 1; }\n";
    std::ofstream file_b(input_dir / "b.cpp");
    file_b << "int g(int q) { return q + 1; }\n";
    std::ofstream file_c(input_dir / "c.cpp");
    file_c << "int h(int r) { return r * 2; }\n";
  }

  std::vector<std::filesystem::path> outputs;
  for (unsigned threads : {0u, 1u, 2u, 4u, 8u}) {
    mila::AnalysisOptions options;
    options.current_dir = input_dir;
    options.output_dir = temp.path / ("out" + std::to_string(threads));
    options.threads = threads;
    options.kgram_size = 3;
    options.normalization = mila::NormalizationMode::LocalConsistent;

    const auto summary = mila::run_analysis(options);
    EXPECT_EQ(summary.pairs_compared, 3u);
    if (threads == 0u) {
      EXPECT_GE(summary.threads_used, 1u);
      EXPECT_LE(summary.threads_used, 3u);
    }
    outputs.push_back(options.output_dir);
  }

  mila::AnalysisOptions capped_options;
  capped_options.current_dir = input_dir;
  capped_options.output_dir = temp.path / "out_capped";
  capped_options.threads = 1000;
  capped_options.kgram_size = 3;
  capped_options.normalization = mila::NormalizationMode::LocalConsistent;
  const auto capped_summary = mila::run_analysis(capped_options);
  EXPECT_EQ(capped_summary.pairs_compared, 3u);
  EXPECT_EQ(capped_summary.threads_used, 3u);
  outputs.push_back(capped_options.output_dir);

  for (const char* filename : {"comparisons.csv", "summary.txt"}) {
    const std::string baseline = read_file_text(outputs[0] / filename);
    for (std::size_t i = 1; i < outputs.size(); ++i) {
      EXPECT_EQ(baseline, read_file_text(outputs[i] / filename));
    }
  }
}

TEST(Cli, AnalyzeEvaluateAndInvalidArguments) {
  TempDir temp;
  ASSERT_FALSE(temp.path.empty());

  const auto input_dir = temp.path / "in";
  std::filesystem::create_directories(input_dir);
  {
    std::ofstream file_a(input_dir / "a.cpp");
    file_a << "int f(int x) { return x + 1; }\n";
    std::ofstream file_b(input_dir / "b.cpp");
    file_b << "int g(int q) { return q + 1; }\n";
  }

  std::vector<std::filesystem::path> output_dirs;
  for (const char* threads : {"0", "1", "2", "4", "8", "1000"}) {
    const auto out = temp.path / (std::string("out") + threads);
    const int exit_code = run_cli({
        "analyze",
        "--current", input_dir.string(),
        "--output", out.string(),
        "--threads", threads,
        "--kgram-size", "3",
        "--normalization", "local",
        "--mode", "exact",
    });
    EXPECT_EQ(exit_code, 0);
    output_dirs.push_back(out);
  }

  const auto baseline_snapshot = snapshot_dir(output_dirs[0]);
  for (std::size_t i = 1; i < output_dirs.size(); ++i) {
    EXPECT_EQ(baseline_snapshot, snapshot_dir(output_dirs[i]));
  }

  EXPECT_EQ(run_cli({"analyze", "--current", input_dir.string(),
                     "--output", (temp.path / "approx_out").string(),
                     "--mode", "approximate", "--max-gap", "4", "--kgram-size", "3"}), 0);

  EXPECT_EQ(run_cli({"evaluate", "--dataset", MILA_EVAL_DATA_DIR, "--split", "dev",
                     "--normalization", "local", "--mode", "exact", "--kgram-size", "10", "--threshold", "0.25"}), 0);
  EXPECT_EQ(run_cli({"analyze", "--bad"}), 2);
  EXPECT_EQ(run_cli({"analyze", "--current", input_dir.string(),
                     "--output", (temp.path / "bad_norm").string(),
                     "--normalization", "nope"}), 2);
  EXPECT_EQ(run_cli({"--help"}), 0);
  EXPECT_EQ(run_cli({"analyze", "--help"}), 0);
  EXPECT_EQ(run_cli({"analyze", "--current", input_dir.string(), "--output", (temp.path / "bad_gap").string(), "--max-gap", "-1"}), 2);
  EXPECT_EQ(run_cli({"analyze", "--current", input_dir.string(), "--output", (temp.path / "bad_nan").string(), "--threshold", "nan"}), 2);
  EXPECT_EQ(run_cli({"analyze", "--current", input_dir.string(), "--output", (temp.path / "bad_inf").string(), "--threshold", "inf"}), 2);
  EXPECT_EQ(run_cli({"analyze", "--current", input_dir.string(), "--output", (temp.path / "bad_gt1").string(), "--threshold", "1.5"}), 2);
  EXPECT_EQ(run_cli({"analyze", "--output", (temp.path / "missing_current").string()}), 2);
  EXPECT_EQ(run_cli({"evaluate", "--dataset", MILA_EVAL_DATA_DIR, "--split", "bad"}), 2);
  EXPECT_EQ(run_cli({"analyze", "--current", input_dir.string(), "--output", (temp.path / "bad_containment").string(), "--containment-threshold", "nan"}), 2);
}
