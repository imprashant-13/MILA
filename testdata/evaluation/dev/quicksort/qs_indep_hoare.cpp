#include <algorithm>
#include <iostream>
#include <vector>

// Hoare-style iterative quicksort using an explicit stack
void iterativeSort(std::vector<int>& nums) {
  if (nums.size() < 2) return;
  std::vector<std::pair<int, int>> stack;
  stack.emplace_back(0, static_cast<int>(nums.size()) - 1);

  while (!stack.empty()) {
    auto [lo, hi] = stack.back();
    stack.pop_back();
    if (lo >= hi) continue;

    int pivot = nums[static_cast<size_t>(lo + (hi - lo) / 2)];
    int i = lo - 1;
    int j = hi + 1;
    while (true) {
      do { ++i; } while (nums[static_cast<size_t>(i)] < pivot);
      do { --j; } while (nums[static_cast<size_t>(j)] > pivot);
      if (i >= j) break;
      std::swap(nums[static_cast<size_t>(i)], nums[static_cast<size_t>(j)]);
    }
    stack.emplace_back(lo, j);
    stack.emplace_back(j + 1, hi);
  }
}

int main() {
  int count = 0;
  if (!(std::cin >> count) || count <= 0) return 0;
  std::vector<int> nums(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) std::cin >> nums[static_cast<size_t>(i)];
  iterativeSort(nums);
  for (int x : nums) std::cout << x << '\n';
  return 0;
}
