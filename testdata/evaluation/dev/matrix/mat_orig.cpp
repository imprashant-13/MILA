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

int main() {
  std::ios::sync_with_stdio(false);
  std::cin.tie(nullptr);
  Matrix a = readMatrix();
  Matrix b = readMatrix();
  Matrix c = multiply(a, b);
  for (int r = 0; r < c.rows; ++r) {
    for (int col = 0; col < c.cols; ++col) {
      std::cout << c.data[static_cast<size_t>(r)][static_cast<size_t>(col)] << ' ';
    }
    std::cout << '\n';
  }
  return 0;
}
