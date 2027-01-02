#include "mila/evaluation.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <set>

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

TEST(Evaluation, DatasetIntegrityAndNoSplitLeakage) {
  const std::filesystem::path root = MILA_EVAL_DATA_DIR;
  const auto labels = mila::load_labels_csv(root / "labels.csv");
  ASSERT_EQ(labels.size(), 53u);

  std::set<std::string> dev_families;
  std::set<std::string> test_families;
  std::size_t dev_pos = 0, dev_neg = 0, test_pos = 0, test_neg = 0;

  for (const auto& entry : labels) {
    EXPECT_TRUE(std::filesystem::is_regular_file(root / entry.submission_a)) << entry.submission_a;
    EXPECT_TRUE(std::filesystem::is_regular_file(root / entry.submission_b)) << entry.submission_b;
    if (entry.split == "dev") {
      entry.label == 1 ? ++dev_pos : ++dev_neg;
      if (entry.family != "cross") dev_families.insert(entry.family);
    } else {
      entry.label == 1 ? ++test_pos : ++test_neg;
      if (entry.family != "cross") test_families.insert(entry.family);
    }
  }

  EXPECT_GT(dev_pos, 0u);
  EXPECT_GT(dev_neg, 0u);
  EXPECT_GT(test_pos, 0u);
  EXPECT_GT(test_neg, 0u);

  for (const auto& fam : dev_families) {
    EXPECT_FALSE(test_families.contains(fam)) << "family leaked across splits: " << fam;
  }
}

TEST(Evaluation, RejectsInvalidOptionsAndIsolatesFileErrors) {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();

  auto bad_opts = [&](auto mutate) {
    mila::EvaluationOptions opts;
    opts.dataset_dir = MILA_EVAL_DATA_DIR;
    mutate(opts);
    EXPECT_THROW(mila::run_evaluation(opts), std::invalid_argument);
  };
  bad_opts([](auto& o) { o.split = "invalid"; });
  bad_opts([](auto& o) { o.kgram_size = 0; });
  bad_opts([&](auto& o) { o.threshold = nan; });
  bad_opts([&](auto& o) { o.threshold = inf; });
  bad_opts([](auto& o) { o.threshold = 1.1; });
  bad_opts([&](auto& o) { o.containment_threshold = nan; });
  bad_opts([](auto& o) { o.containment_threshold = -0.1; });
  bad_opts([](auto& o) { o.containment_threshold = 1.01; });

  std::string tmpl = (std::filesystem::temp_directory_path() / "mila_eval_dir_XXXXXX").string();
  ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
  const std::filesystem::path dir = tmpl;
  struct Cleanup {
    std::filesystem::path p;
    ~Cleanup() {
      std::error_code ec;
      std::filesystem::remove_all(p, ec);
    }
  } cleanup{dir};

  std::ofstream(dir / "a.cpp") << "int f(int x) { int y = x + 1; return y * 2; }\n";
  std::ofstream(dir / "b.cpp") << "int g(int a) { int b = a + 1; return b * 2; }\n";
  std::ofstream(dir / "empty.cpp") << "";
  std::ofstream(dir / "labels.csv")
      << "submission_a,submission_b,label,relationship,split,family\n"
      << "a.cpp,b.cpp,1,identifier_renaming,test,demo\n"
      << "a.cpp,missing.cpp,1,exact_copy,test,demo\n"
      << "a.cpp,empty.cpp,0,unrelated_program,test,demo\n";

  mila::EvaluationOptions opts;
  opts.dataset_dir = dir;
  opts.split = "test";
  opts.kgram_size = 6;
  opts.threshold = 0.5;
  opts.normalization = mila::NormalizationMode::LocalConsistent;

  const auto res = mila::run_evaluation(opts);
  EXPECT_EQ(res.pairs_evaluated, 1u);
  EXPECT_EQ(res.overall.matrix.tp, 1u);
  EXPECT_EQ(res.overall.matrix.fp, 0u);
  EXPECT_EQ(res.overall.matrix.tn, 0u);
  EXPECT_EQ(res.overall.matrix.fn, 0u);
  EXPECT_EQ(res.relationship_total.at("identifier_renaming"), 1u);
  EXPECT_EQ(res.relationship_hits.at("identifier_renaming"), 1u);
  EXPECT_EQ(res.errors.size(), 2u);
}

TEST(Evaluation, ContainmentStarterAndApproximateWorkEndToEnd) {
  std::string tmpl = (std::filesystem::temp_directory_path() / "mila_eval_feat_XXXXXX").string();
  ASSERT_NE(mkdtemp(tmpl.data()), nullptr);
  const std::filesystem::path dir = tmpl;
  struct Cleanup {
    std::filesystem::path p;
    ~Cleanup() {
      std::error_code ec;
      std::filesystem::remove_all(p, ec);
    }
  } cleanup{dir};

  std::ofstream(dir / "starter.cpp")
      << "struct S { int a; int b; int c; int d; int e; };\n";
  std::ofstream(dir / "small.cpp")
      << "int core(int x) { int t = x + 1; int u = t * 2; return u - 3; }\n";
  std::ofstream(dir / "large.cpp")
      << "int h1(int n) { int s = 0; for (int i = 0; i < n; ++i) s += i; return s; }\n"
      << "int h2(int n) { int p = 1; for (int i = 1; i < n; ++i) p *= i; return p; }\n"
      << "int h3(int n) { int q = 0; while (n > 0) { q += n % 10; n /= 10; } return q; }\n"
      << "int impl(int v) { int m = v + 1; int w = m * 2; return w - 3; }\n";
  std::ofstream(dir / "st_a.cpp")
      << "struct S { int a; int b; int c; int d; int e; };\n"
      << "int only_a(int z) { return z * 7 + 3; }\n";
  std::ofstream(dir / "st_b.cpp")
      << "struct S { int a; int b; int c; int d; int e; };\n"
      << "int only_b(int k) { return k / 2 - 9; }\n";
  std::ofstream(dir / "frag_a.cpp")
      << "int work(int x) { int a = x + 1; int b = a * 2; int c = b + 3; return c; }\n";
  std::ofstream(dir / "frag_b.cpp")
      << "int work(int x) { int a = x + 1; int b = a + 2; int c = b + 3; return c; }\n";

  std::ofstream(dir / "labels.csv")
      << "submission_a,submission_b,label,relationship,split,family\n"
      << "small.cpp,large.cpp,1,asymmetric_containment,dev,cont\n"
      << "st_a.cpp,st_b.cpp,0,shared_boilerplate,dev,st\n"
      << "frag_a.cpp,frag_b.cpp,1,fragmented_edit,test,frag\n";

  // 1. Without starter exclusion or containment_threshold: small->large is FN, shared_boilerplate is FP.
  mila::EvaluationOptions cont_opts;
  cont_opts.dataset_dir = dir;
  cont_opts.split = "dev";
  cont_opts.kgram_size = 10;
  cont_opts.threshold = 0.70;
  cont_opts.normalization = mila::NormalizationMode::LocalConsistent;
  const auto without_c = mila::run_evaluation(cont_opts);
  EXPECT_EQ(without_c.overall.matrix.tp, 0u);
  EXPECT_EQ(without_c.overall.matrix.fp, 1u);

  // 2. Adding starter exclusion removes the shared_boilerplate FP; containment_threshold catches small->large.
  cont_opts.containment_threshold = 0.90;
  cont_opts.starter_files = {dir / "starter.cpp"};
  const auto with_c_and_starter = mila::run_evaluation(cont_opts);
  EXPECT_EQ(with_c_and_starter.overall.matrix.tp, 1u);
  EXPECT_EQ(with_c_and_starter.overall.matrix.fp, 0u);
  EXPECT_EQ(with_c_and_starter.overall.matrix.tn, 1u);
  EXPECT_EQ(with_c_and_starter.overall.matrix.fn, 0u);
  EXPECT_DOUBLE_EQ(with_c_and_starter.overall.f1, 1.0);

  // 3. Approximate mode bridges a single-token edit that splits a match below kgram_size.
  mila::EvaluationOptions frag_opts;
  frag_opts.dataset_dir = dir;
  frag_opts.split = "test";
  frag_opts.kgram_size = 22;
  frag_opts.threshold = 0.70;
  frag_opts.normalization = mila::NormalizationMode::LocalConsistent;
  frag_opts.match_mode = mila::MatchMode::Exact;
  EXPECT_EQ(mila::run_evaluation(frag_opts).overall.matrix.tp, 0u);

  frag_opts.match_mode = mila::MatchMode::Approximate;
  frag_opts.max_gap = 6;
  EXPECT_EQ(mila::run_evaluation(frag_opts).overall.matrix.tp, 1u);
}
