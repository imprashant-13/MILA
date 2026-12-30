#include <iostream>
#include <vector>

int binarySearchClosed(const std::vector<int>& sorted, int target) {
  int lo = 0;
  int hi = static_cast<int>(sorted.size()) - 1;
  while (lo <= hi) {
    int mid = lo + (hi - lo) / 2;
    if (sorted[static_cast<size_t>(mid)] == target) return mid;
    if (sorted[static_cast<size_t>(mid)] < target) lo = mid + 1;
    else hi = mid - 1;
  }
  return -1;
}

int main() {
  int n = 0, target = 0;
  if (!(std::cin >> n >> target) || n < 0) return 0;
  std::vector<int> values(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) std::cin >> values[static_cast<size_t>(i)];
  std::cout << binarySearchClosed(values, target) << '\n';
  return 0;
}
