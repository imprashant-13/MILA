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
