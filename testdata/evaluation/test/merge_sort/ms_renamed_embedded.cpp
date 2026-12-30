#include <iostream>
#include <string>
#include <vector>

void showBanner(const std::string& msg) {
  std::cout << "=== " << msg << " ===\n";
}

void combineHalves(std::vector<int>& buf, int lo, int split, int hi) {
  std::vector<int> scratch;
  scratch.reserve(static_cast<size_t>(hi - lo + 1));
  int p = lo;
  int q = split + 1;
  while (p <= split && q <= hi) {
    if (buf[static_cast<size_t>(p)] <= buf[static_cast<size_t>(q)]) {
      scratch.push_back(buf[static_cast<size_t>(p++)]);
    } else {
      scratch.push_back(buf[static_cast<size_t>(q++)]);
    }
  }
  while (p <= split) scratch.push_back(buf[static_cast<size_t>(p++)]);
  while (q <= hi) scratch.push_back(buf[static_cast<size_t>(q++)]);
  for (size_t idx = 0; idx < scratch.size(); ++idx) {
    buf[static_cast<size_t>(lo) + idx] = scratch[idx];
  }
}

void sortRecursive(std::vector<int>& buf, int lo, int hi) {
  if (lo >= hi) return;
  int split = lo + (hi - lo) / 2;
  sortRecursive(buf, lo, split);
  sortRecursive(buf, split + 1, hi);
  combineHalves(buf, lo, split, hi);
}

int main() {
  showBanner("merge sort");
  std::vector<int> nums{5, 2, 9, 1, 5, 6};
  sortRecursive(nums, 0, static_cast<int>(nums.size()) - 1);
  for (int v : nums) std::cout << v << ' ';
  std::cout << '\n';
  return 0;
}
