#include "mila/evaluation.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>

namespace {

struct TempCsv {
  std::filesystem::path path;

  explicit TempCsv(std::string_view content) {
    std::string tmpl = (std::filesystem::temp_directory_path() / "mila_eval_XXXXXX.csv").string();
    const int fd = mkstemps(tmpl.data(), 4);
    if (fd < 0) {
      ADD_FAILURE() << "mkstemps failed: " << errno;
      return;
    }
    std::size_t written = 0;
    while (written < content.size()) {
      const ssize_t n = write(fd, content.data() + written, content.size() - written);
      if (n < 0 && errno == EINTR) {
        continue;
      }
      if (n <= 0) {
        ADD_FAILURE() << "write failed: " << errno;
        break;
      }
      written += static_cast<std::size_t>(n);
    }
    close(fd);
    path = tmpl;
  }

  ~TempCsv() {
    if (!path.empty()) {
      std::error_code ec;
      std::filesystem::remove(path, ec);
    }
  }
};

}  // namespace

TEST(Evaluation, MetricsAndFixture) {
  const auto metrics = mila::compute_metrics({3, 1, 4, 2});
  EXPECT_DOUBLE_EQ(metrics.precision, 0.75);
  EXPECT_DOUBLE_EQ(metrics.recall, 0.6);
  EXPECT_NEAR(metrics.f1, 0.6666667, 1e-6);

  EXPECT_DOUBLE_EQ(mila::compute_metrics({}).f1, 0.0);

  const auto labels = mila::load_labels_csv(std::filesystem::path(MILA_EVAL_DATA_DIR) / "labels.csv");
  EXPECT_GE(labels.size(), 30u);

  const double nan = std::numeric_limits<double>::quiet_NaN();
  EXPECT_THROW(mila::run_evaluation(MILA_EVAL_DATA_DIR, "dev", 10, nan), std::invalid_argument);
}

TEST(Evaluation, CsvParserHandlesCrlfQuotedNewlinesAndRejectsTrailingJunk) {
  TempCsv valid(
      "submission_a,submission_b,label,relationship,split,family\r\n"
      "\"a.cpp\",\"b.cpp\",1,\"exact\r\ncopy\",dev,fam\r\n");
  ASSERT_FALSE(valid.path.empty());

  const auto rows = mila::load_labels_csv(valid.path);
  ASSERT_EQ(rows.size(), 1u);
  EXPECT_EQ(rows[0].relationship, "exact\r\ncopy");

  TempCsv invalid(
      "submission_a,submission_b,label,relationship,split,family\n"
      "\"a.cpp\"junk,b.cpp,1,exact_copy,dev,fam\n");
  ASSERT_FALSE(invalid.path.empty());

  EXPECT_THROW(mila::load_labels_csv(invalid.path), std::runtime_error);
}

TEST(Evaluation, StrictLabelsAndUtf8Bom) {
  TempCsv valid("\xEF\xBB\xBFsubmission_a,submission_b,label,relationship,split,family\n"
                "a.cpp,b.cpp,1,exact_copy,dev,fam\n");
  ASSERT_FALSE(valid.path.empty());
  EXPECT_EQ(mila::load_labels_csv(valid.path).size(), 1u);

  for (const std::string label : {"+1", " 1", "1 "}) {
    TempCsv invalid("submission_a,submission_b,label,relationship,split,family\n"
                    "a.cpp,b.cpp," + label + ",exact_copy,dev,fam\n");
    EXPECT_THROW(mila::load_labels_csv(invalid.path), std::runtime_error);
  }
  TempCsv empty("submission_a,submission_b,label,relationship,split,family\n"
                "a.cpp,b.cpp,1,,dev,fam\n");
  EXPECT_THROW(mila::load_labels_csv(empty.path), std::runtime_error);
  TempCsv bad_split("submission_a,submission_b,label,relationship,split,family\n"
                    "a.cpp,b.cpp,1,exact_copy,all,fam\n");
  EXPECT_THROW(mila::load_labels_csv(bad_split.path), std::runtime_error);
}
