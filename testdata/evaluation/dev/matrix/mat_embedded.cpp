#include <cmath>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

struct Matrix {
  int rows;
  int cols;
  std::vector<std::vector<double>> data;
};

Matrix multiply(const Matrix& a, const Matrix& b) {
  if (a.cols != b.rows) return {0, 0, {}};
  Matrix out{a.rows, b.cols, std::vector<std::vector<double>>(static_cast<size_t>(a.rows), std::vector<double>(static_cast<size_t>(b.cols), 0.0))};
  for (int i = 0; i < a.rows; ++i) {
    for (int k = 0; k < a.cols; ++k) {
      double aik = a.data[static_cast<size_t>(i)][static_cast<size_t>(k)];
      for (int j = 0; j < b.cols; ++j) {
        out.data[static_cast<size_t>(i)][static_cast<size_t>(j)] += aik * b.data[static_cast<size_t>(k)][static_cast<size_t>(j)];
      }
    }
  }
  return out;
}

static void printHistogram(const std::vector<double>& samples, int buckets) {
  if (samples.empty() || buckets <= 0) return;
  double lo = samples[0], hi = samples[0];
  for (double x : samples) { lo = std::min(lo, x); hi = std::max(hi, x); }
  double span = (hi - lo) > 1e-9 ? (hi - lo) : 1.0;
  std::vector<int> counts(static_cast<size_t>(buckets), 0);
  for (double x : samples) {
    int idx = static_cast<int>(((x - lo) / span) * (buckets - 1));
    if (idx < 0) idx = 0;
    if (idx >= buckets) idx = buckets - 1;
    ++counts[static_cast<size_t>(idx)];
  }
  for (int b = 0; b < buckets; ++b) {
    std::cout << "bucket[" << b << "]=" << counts[static_cast<size_t>(b)] << '\n';
  }
}

int main() {
  std::string mode;
  if (!(std::cin >> mode)) return 0;
  if (mode == "hist") {
    int n = 0, buckets = 5;
    std::cin >> n >> buckets;
    std::vector<double> vals(static_cast<size_t>(n));
    for (double& v : vals) std::cin >> v;
    printHistogram(vals, buckets);
    return 0;
  }
  Matrix lhs{2, 2, {{1.0, 2.0}, {3.0, 4.0}}};
  Matrix rhs{2, 2, {{5.0, 6.0}, {7.0, 8.0}}};
  Matrix prod = multiply(lhs, rhs);
  double energy = 0.0;
  for (const auto& row : prod.data) {
    for (double val : row) energy += std::fabs(val);
  }
  std::cout << std::fixed << std::setprecision(2) << energy << '\n';
  return 0;
}
