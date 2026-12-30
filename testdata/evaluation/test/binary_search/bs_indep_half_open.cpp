#include <iostream>
#include <vector>

// Recursive half-open binary search (independent implementation).
static size_t findHalfOpen(const std::vector<int>& arr, size_t left, size_t right, int key) {
  if (left >= right) return arr.size();
  const size_t pivot = left + ((right - left) >> 1);
  if (arr[pivot] < key) return findHalfOpen(arr, pivot + 1, right, key);
  if (arr[pivot] > key) return findHalfOpen(arr, left, pivot, key);
  return pivot;
}

int main() {
  std::ios::sync_with_stdio(false);
  std::cin.tie(nullptr);
  size_t len = 0;
  int query = 0;
  if (!(std::cin >> len >> query)) return 0;
  std::vector<int> buf(len);
  for (auto& elem : buf) std::cin >> elem;
  const size_t idx = findHalfOpen(buf, 0, buf.size(), query);
  std::cout << (idx == buf.size() ? -1 : static_cast<long long>(idx)) << '\n';
  return 0;
}
