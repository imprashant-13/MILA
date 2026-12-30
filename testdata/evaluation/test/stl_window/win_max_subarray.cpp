#include <algorithm>
#include <deque>
#include <iostream>
#include <vector>

int main() {
  std::ios::sync_with_stdio(false);
  std::cin.tie(nullptr);

  int n = 0, w = 0;
  if (!(std::cin >> n >> w) || n <= 0 || w <= 0) return 0;

  std::vector<int> nums(static_cast<size_t>(n));
  for (int& x : nums) std::cin >> x;

  std::deque<int> dq;
  for (int i = 0; i < n; ++i) {
    while (!dq.empty() && dq.front() <= i - w) dq.pop_front();
    while (!dq.empty() && nums[static_cast<size_t>(dq.back())] <= nums[static_cast<size_t>(i)]) dq.pop_back();
    dq.push_back(i);
    if (i >= w - 1) std::cout << nums[static_cast<size_t>(dq.front())] << '\n';
  }
  return 0;
}
