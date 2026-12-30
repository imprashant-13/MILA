#include <algorithm>
#include <iostream>
#include <unordered_map>
#include <utility>
#include <vector>

int main() {
  std::ios::sync_with_stdio(false);
  std::cin.tie(nullptr);

  int k = 0;
  if (!(std::cin >> k) || k <= 0) return 0;

  std::unordered_map<int, int> histogram;
  int value = 0;
  while (std::cin >> value) {
    ++histogram[value];
  }

  std::vector<std::pair<int, int>> ranked(histogram.begin(), histogram.end());
  std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
    if (a.second != b.second) return a.second > b.second;
    return a.first < b.first;
  });

  const int limit = std::min(k, static_cast<int>(ranked.size()));
  for (int i = 0; i < limit; ++i) {
    std::cout << ranked[static_cast<size_t>(i)].first << '\n';
  }
  return 0;
}
