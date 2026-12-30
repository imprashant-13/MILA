#include <iostream>
#include <utility>
#include <vector>

// Forward declaration so functions can be reordered relative to qs_orig.cpp
void sortRange(std::vector<int>& buf, int lo, int hi);
int partitionBuf(std::vector<int>& buf, int lo, int hi);

int main() {
  int count = 0;
  if (!(std::cin >> count) || count <= 0) return 0;
  std::vector<int> items(static_cast<size_t>(count));
  for (int& item : items) std::cin >> item;
  sortRange(items, 0, count - 1);
  for (int item : items) std::cout << item << ' ';
  std::cout << '\n';
  return 0;
}

void sortRange(std::vector<int>& buf, int lo, int hi) {
  if (lo >= hi) return;
  int pivot_pos = partitionBuf(buf, lo, hi);
  sortRange(buf, lo, pivot_pos - 1);
  sortRange(buf, pivot_pos + 1, hi);
}

int partitionBuf(std::vector<int>& buf, int lo, int hi) {
  int pivot_val = buf[static_cast<size_t>(hi)];
  int write_idx = lo;
  for (int scan = lo; scan < hi; ++scan) {
    if (buf[static_cast<size_t>(scan)] <= pivot_val) {
      std::swap(buf[static_cast<size_t>(write_idx)], buf[static_cast<size_t>(scan)]);
      ++write_idx;
    }
  }
  std::swap(buf[static_cast<size_t>(write_idx)], buf[static_cast<size_t>(hi)]);
  return write_idx;
}
