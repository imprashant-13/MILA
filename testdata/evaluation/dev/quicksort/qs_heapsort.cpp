#include <iostream>
#include <vector>

int main() {
  int n = 0;
  if (!(std::cin >> n) || n <= 0) return 0;
  std::vector<int> values(static_cast<size_t>(n));
  for (int& v : values) std::cin >> v;

  // Heap sort (different algorithm for same problem)
  auto siftDown = [&](int start, int end) {
    int root = start;
    while (2 * root + 1 <= end) {
      int child = 2 * root + 1;
      int swap_idx = root;
      if (values[static_cast<size_t>(swap_idx)] < values[static_cast<size_t>(child)]) {
        swap_idx = child;
      }
      if (child + 1 <= end &&
          values[static_cast<size_t>(swap_idx)] < values[static_cast<size_t>(child + 1)]) {
        swap_idx = child + 1;
      }
      if (swap_idx == root) return;
      std::swap(values[static_cast<size_t>(root)], values[static_cast<size_t>(swap_idx)]);
      root = swap_idx;
    }
  };

  for (int start = (n - 2) / 2; start >= 0; --start) siftDown(start, n - 1);
  for (int end = n - 1; end > 0; --end) {
    std::swap(values[0], values[static_cast<size_t>(end)]);
    siftDown(0, end - 1);
  }
  for (int v : values) std::cout << v << ' ';
  std::cout << '\n';
  return 0;
}
