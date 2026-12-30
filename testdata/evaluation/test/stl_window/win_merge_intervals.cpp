#include <algorithm>
#include <iostream>
#include <utility>
#include <vector>

int main() {
  std::ios::sync_with_stdio(false);
  std::cin.tie(nullptr);

  int n = 0;
  if (!(std::cin >> n) || n <= 0) return 0;

  std::vector<std::pair<int, int>> spans(static_cast<size_t>(n));
  for (auto& [l, r] : spans) std::cin >> l >> r;

  std::sort(spans.begin(), spans.end());
  std::vector<std::pair<int, int>> merged;
  for (const auto& [l, r] : spans) {
    if (merged.empty() || l > merged.back().second) merged.emplace_back(l, r);
    else merged.back().second = std::max(merged.back().second, r);
  }
  for (const auto& [l, r] : merged) std::cout << l << ' ' << r << '\n';
  return 0;
}
