#include <algorithm>
#include <iostream>
#include <vector>

struct Item {
  int weight;
  int value;
};

// Slightly edited starter (guards negative weight/value input).
std::vector<Item> loadItems(int count) {
  std::vector<Item> items;
  if (count <= 0) return items;
  items.reserve(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) {
    int w = 0, v = 0;
    if (std::cin >> w >> v && w >= 0) {
      items.push_back({w, v});
    }
  }
  return items;
}

int solveKnapsack(const std::vector<Item>& items, int capacity) {
  std::vector<int> dp(static_cast<size_t>(capacity) + 1, 0);
  for (const auto& item : items) {
    if (item.weight > capacity) continue;
    for (int cap = capacity; cap >= item.weight; --cap) {
      int candidate = dp[static_cast<size_t>(cap - item.weight)] + item.value;
      if (candidate > dp[static_cast<size_t>(cap)]) {
        dp[static_cast<size_t>(cap)] = candidate;
      }
    }
  }
  return dp[static_cast<size_t>(capacity)];
}

int main() {
  int count = 0;
  int capacity = 0;
  if (!(std::cin >> count >> capacity) || count < 0 || capacity < 0) return 0;
  auto items = loadItems(count);
  std::cout << solveKnapsack(items, capacity) << '\n';
  return 0;
}
