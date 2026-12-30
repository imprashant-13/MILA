#include <iostream>
#include <string>
#include <vector>

struct Item {
  int weight;
  int value;
};

std::vector<Item> loadItems(int count) {
  std::vector<Item> items;
  items.reserve(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) {
    int w = 0, v = 0;
    std::cin >> w >> v;
    items.push_back({w, v});
  }
  return items;
}

static void reportSummary(const std::string& label, const std::vector<Item>& entries) {
  long long total_weight = 0;
  long long total_value = 0;
  for (const auto& entry : entries) {
    total_weight += entry.weight;
    total_value += entry.value;
  }
  std::cout << label << ": w=" << total_weight << " v=" << total_value << '\n';
}

int optimizeBudget(const std::vector<Item>& items, int capacity, bool verbose) {
  if (verbose) reportSummary("input", items);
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
  int answer = dp[static_cast<size_t>(capacity)];
  if (verbose) std::cout << "best=" << answer << '\n';
  return answer;
}

int main() {
  int count = 0, capacity = 0;
  std::string flag;
  if (!(std::cin >> count >> capacity)) return 0;
  auto items = loadItems(count);
  bool verbose = (std::cin >> flag) && (flag == "verbose");
  std::cout << optimizeBudget(items, capacity, verbose) << '\n';
  return 0;
}
