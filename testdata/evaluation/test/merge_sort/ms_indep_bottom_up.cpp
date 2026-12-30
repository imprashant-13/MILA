#include <algorithm>
#include <iostream>
#include <vector>

// Bottom-up iterative merge sort (different style/implementation)
void bottomUpMergeSort(std::vector<int>& data) {
  const size_t n = data.size();
  std::vector<int> buffer(n);
  for (size_t width = 1; width < n; width *= 2) {
    for (size_t left = 0; left < n; left += 2 * width) {
      const size_t mid = std::min(left + width, n);
      const size_t right = std::min(left + 2 * width, n);
      std::merge(data.begin() + static_cast<ptrdiff_t>(left),
                 data.begin() + static_cast<ptrdiff_t>(mid),
                 data.begin() + static_cast<ptrdiff_t>(mid),
                 data.begin() + static_cast<ptrdiff_t>(right),
                 buffer.begin() + static_cast<ptrdiff_t>(left));
    }
    data.swap(buffer);
  }
}

int main() {
  int count = 0;
  if (!(std::cin >> count) || count <= 0) return 0;
  std::vector<int> items(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) std::cin >> items[static_cast<size_t>(i)];
  bottomUpMergeSort(items);
  for (int item : items) std::cout << item << '\n';
  return 0;
}
