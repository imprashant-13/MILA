#include <cstddef>
#include <iostream>
#include <vector>

class Grid2D {
 public:
  Grid2D(std::size_t h, std::size_t w) : height_(h), width_(w), cells_(h * w, 0.0) {}
  double& at(std::size_t y, std::size_t x) { return cells_[y * width_ + x]; }
  double at(std::size_t y, std::size_t x) const { return cells_[y * width_ + x]; }
  std::size_t height() const { return height_; }
  std::size_t width() const { return width_; }

 private:
  std::size_t height_;
  std::size_t width_;
  std::vector<double> cells_;
};

Grid2D product(const Grid2D& left, const Grid2D& right) {
  Grid2D ans(left.height(), right.width());
  std::size_t inner = left.width();
  for (std::size_t y = 0; y < ans.height(); ++y) {
    for (std::size_t x = 0; x < ans.width(); ++x) {
      double acc = 0.0;
      for (std::size_t t = 0; t < inner; ++t) {
        acc += left.at(y, t) * right.at(t, x);
      }
      ans.at(y, x) = acc;
    }
  }
  return ans;
}

int main() {
  std::size_t h1 = 0, w1 = 0, h2 = 0, w2 = 0;
  if (!(std::cin >> h1 >> w1)) return 0;
  Grid2D first(h1, w1);
  for (std::size_t y = 0; y < h1; ++y)
    for (std::size_t x = 0; x < w1; ++x) std::cin >> first.at(y, x);
  if (!(std::cin >> h2 >> w2) || w1 != h2) return 1;
  Grid2D second(h2, w2);
  for (std::size_t y = 0; y < h2; ++y)
    for (std::size_t x = 0; x < w2; ++x) std::cin >> second.at(y, x);
  auto res = product(first, second);
  double checksum = 0.0;
  for (std::size_t y = 0; y < res.height(); ++y)
    for (std::size_t x = 0; x < res.width(); ++x) checksum += res.at(y, x);
  std::cout << checksum << '\n';
  return 0;
}
