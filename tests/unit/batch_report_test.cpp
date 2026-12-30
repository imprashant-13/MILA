#include "mila/analyzer.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>

namespace {

struct TempDir {
  std::filesystem::path path;

  TempDir() {
    std::string tmpl = (std::filesystem::temp_directory_path() / "mila_report_XXXXXX").string();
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

void write_file(const std::filesystem::path& path, std::string_view content) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream out(path);
  out << content;
}

}  // namespace

TEST(Reports, EscapingAndNames) {
  EXPECT_EQ(mila::csv_escape("a,b"), "\"a,b\"");
  EXPECT_EQ(mila::csv_escape("a\"b"), "\"a\"\"b\"");
  EXPECT_EQ(mila::csv_escape("=SUM(A1)"), "'=SUM(A1)");
  EXPECT_EQ(mila::csv_escape("+cmd"), "'+cmd");
  EXPECT_EQ(mila::csv_escape("-1+1"), "'-1+1");
  EXPECT_EQ(mila::csv_escape("@foo"), "'@foo");
  EXPECT_EQ(mila::csv_escape("=a,b"), "\"'=a,b\"");

  const auto filename = mila::pair_report_filename("a/b", "c");
  EXPECT_LT(filename.size(), 255u);
  EXPECT_NE(filename, mila::pair_report_filename("a", "b/c"));
}

TEST(Reports, RejectsNaNThresholdAndSymlinkOutput) {
  TempDir temp;
  ASSERT_FALSE(temp.path.empty());

  std::filesystem::create_directories(temp.path / "in");
  std::filesystem::create_directories(temp.path / "real_out");
  write_file(temp.path / "in" / "a.cpp", "int a;\n");
  std::filesystem::create_directory_symlink(temp.path / "real_out", temp.path / "link_out");

  mila::AnalysisOptions nan_options;
  nan_options.current_dir = temp.path / "in";
  nan_options.output_dir = temp.path / "out_nan";
  nan_options.threshold = std::numeric_limits<double>::quiet_NaN();
  EXPECT_THROW(mila::run_analysis(nan_options), std::invalid_argument);

  mila::AnalysisOptions symlink_options;
  symlink_options.current_dir = temp.path / "in";
  symlink_options.output_dir = temp.path / "link_out";
  EXPECT_THROW(mila::run_analysis(symlink_options), std::invalid_argument);
}

TEST(Reports, AtomicOutputRejectsNonEmptyDirectory) {
  TempDir temp;
  ASSERT_FALSE(temp.path.empty());

  write_file(temp.path / "in" / "a.cpp", "int a;\n");
  write_file(temp.path / "out" / "keep", "keep");

  mila::AnalysisOptions options;
  options.current_dir = temp.path / "in";
  options.output_dir = temp.path / "out";

  EXPECT_THROW(mila::run_analysis(options), std::invalid_argument);
  EXPECT_TRUE(std::filesystem::exists(temp.path / "out" / "keep"));
}

TEST(Reports, PairCountsExcludeHistoricalPairsAndIgnoreSubdirs) {
  TempDir temp;
  ASSERT_FALSE(temp.path.empty());

  // 3 current + 2 historical => 3*(3-1)/2 + 3*2 = 9 pairs, 0 historical-historical.
  write_file(temp.path / "cur" / "c1.cpp", "int a(int x) { return x + 1; }\n");
  write_file(temp.path / "cur" / "c2.cpp", "int b(int y) { return y + 1; }\n");
  write_file(temp.path / "cur" / "c3.cpp", "int c(int z) { return z * 2; }\n");
  write_file(temp.path / "cur" / "notes.txt", "ignore me");
  write_file(temp.path / "cur" / "nested" / "ignored.cpp", "int ignored();\n");

  write_file(temp.path / "hist" / "h1.cpp", "int h1(int p) { return p + 1; }\n");
  write_file(temp.path / "hist" / "h2.cpp", "int h2(int q) { return q - 3; }\n");

  mila::AnalysisOptions options;
  options.current_dir = temp.path / "cur";
  options.historical_dir = temp.path / "hist";
  options.output_dir = temp.path / "out";
  options.kgram_size = 4;
  options.threads = 2;

  const auto summary = mila::run_analysis(options);
  EXPECT_EQ(summary.current_discovered, 3u);
  EXPECT_EQ(summary.historical_discovered, 2u);
  EXPECT_EQ(summary.pairs_compared, 9u);
  EXPECT_EQ(summary.skipped_or_failed, 1u);  // notes.txt
  EXPECT_TRUE(std::filesystem::exists(options.output_dir / "errors.txt"));
}

TEST(Reports, StarterExclusionRemovesSharedBoilerplateFromBatch) {
  TempDir temp;
  ASSERT_FALSE(temp.path.empty());

  const std::string starter = "struct Pair { int first; int second; }; int readPair() { return 0; }\n";
  write_file(temp.path / "starter.cpp", starter);
  write_file(temp.path / "cur" / "a.cpp", starter + "int solveA(int n) { return n + 42; }\n");
  write_file(temp.path / "cur" / "b.cpp", starter + "double solveB() { return 3.14; }\n");

  mila::AnalysisOptions options;
  options.current_dir = temp.path / "cur";
  options.output_dir = temp.path / "out";
  options.kgram_size = 6;
  options.starter_files = {temp.path / "starter.cpp"};

  const auto summary = mila::run_analysis(options);
  EXPECT_EQ(summary.starter_files_loaded, 1u);
  EXPECT_EQ(summary.pairs_reported, 0u);
}
