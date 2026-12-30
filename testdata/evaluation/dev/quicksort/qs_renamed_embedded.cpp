#include <iostream>
#include <string>
#include <utility>
#include <vector>

// Unrelated banner helper placed BEFORE the copied sort functions
void printStats(const std::vector<int>& nums, const std::string& title) {
  long long sum = 0;
  for (int x : nums) sum += x;
  double avg = nums.empty() ? 0.0 : static_cast<double>(sum) / static_cast<double>(nums.size());
  std::cout << title << ": count=" << nums.size() << " avg=" << avg << '\n';
}

int splitSlice(std::vector<int>& seq, int left, int right) {
  int key = seq[static_cast<size_t>(right)];
  int pos = left;
  for (int cur = left; cur < right; ++cur) {
    if (seq[static_cast<size_t>(cur)] <= key) {
      std::swap(seq[static_cast<size_t>(pos)], seq[static_cast<size_t>(cur)]);
      ++pos;
    }
  }
  std::swap(seq[static_cast<size_t>(pos)], seq[static_cast<size_t>(right)]);
  return pos;
}

void sortSlice(std::vector<int>& seq, int left, int right) {
  if (left >= right) return;
  int mid = splitSlice(seq, left, right);
  sortSlice(seq, left, mid - 1);
  sortSlice(seq, mid + 1, right);
}

int main() {
  std::vector<int> data{9, 4, 7, 1, 3, 8, 2};
  printStats(data, "before");
  sortSlice(data, 0, static_cast<int>(data.size()) - 1);
  printStats(data, "after");
  return 0;
}
