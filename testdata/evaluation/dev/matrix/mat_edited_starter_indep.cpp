#include <iostream>
#include <vector>

struct Matrix {
  int rows;
  int cols;
  std::vector<std::vector<double>> data;
};

// Same slightly edited starter, completely independent transpose + max-entry logic.
Matrix readMatrix() {
  Matrix m{0, 0, {}};
  if (!(std::cin >> m.rows >> m.cols)) return {0, 0, {}};
  if (m.rows <= 0 || m.cols <= 0) return {0, 0, {}};
  m.data.assign(static_cast<size_t>(m.rows), std::vector<double>(static_cast<size_t>(m.cols), 0.0));
  for (int r = 0; r < m.rows; ++r) {
    for (int c = 0; c < m.cols; ++c) {
      std::cin >> m.data[static_cast<size_t>(r)][static_cast<size_t>(c)];
    }
  }
  return m;
}

Matrix transpose(const Matrix& src) {
  Matrix dst{src.cols, src.rows, {}};
  dst.data.assign(static_cast<size_t>(dst.rows), std::vector<double>(static_cast<size_t>(dst.cols), 0.0));
  for (int row = 0; row < src.rows; ++row) {
    for (int col = 0; col < src.cols; ++col) {
      dst.data[static_cast<size_t>(col)][static_cast<size_t>(row)] =
          src.data[static_cast<size_t>(row)][static_cast<size_t>(col)];
    }
  }
  return dst;
}

int main() {
  Matrix src = readMatrix();
  Matrix tr = transpose(src);
  double peak = 0.0;
  for (const auto& line : tr.data) {
    for (double val : line) {
      if (val > peak) peak = val;
    }
  }
  std::cout << tr.rows << ' ' << tr.cols << ' ' << peak << '\n';
  return 0;
}
