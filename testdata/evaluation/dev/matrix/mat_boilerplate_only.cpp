#include <iostream>
#include <vector>

struct Matrix {
  int rows;
  int cols;
  std::vector<std::vector<double>> data;
};

Matrix readMatrix() {
  Matrix m{0, 0, {}};
  std::cin >> m.rows >> m.cols;
  if (m.rows < 0 || m.cols < 0) return {0, 0, {}};
  m.data.assign(static_cast<size_t>(m.rows), std::vector<double>(static_cast<size_t>(m.cols), 0.0));
  for (int r = 0; r < m.rows; ++r) {
    for (int c = 0; c < m.cols; ++c) {
      std::cin >> m.data[static_cast<size_t>(r)][static_cast<size_t>(c)];
    }
  }
  return m;
}

double computeTraceAndNorm(const Matrix& mat, double& frobenius) {
  double trace = 0.0;
  double sum_sq = 0.0;
  int limit = mat.rows < mat.cols ? mat.rows : mat.cols;
  for (int idx = 0; idx < limit; ++idx) {
    trace += mat.data[static_cast<size_t>(idx)][static_cast<size_t>(idx)];
  }
  for (const auto& line : mat.data) {
    for (double entry : line) sum_sq += entry * entry;
  }
  frobenius = sum_sq;
  return trace;
}

int main() {
  std::ios::sync_with_stdio(false);
  std::cin.tie(nullptr);
  Matrix sample = readMatrix();
  double norm_sq = 0.0;
  double tr = computeTraceAndNorm(sample, norm_sq);
  std::cout << tr << ' ' << norm_sq << '\n';
  return 0;
}
