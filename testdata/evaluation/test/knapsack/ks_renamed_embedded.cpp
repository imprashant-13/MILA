#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

// Extra unrelated helper inserted before the copied knapsack logic
void logHeader(const std::string& name, int n) {
  std::cout << "[" << name << "] items=" << n << '\n';
}

struct Pack {
  int mass;
  int gain;
};

int maxProfit(const std::vector<Pack>& list, int limit) {
  std::vector<int> best(static_cast<size_t>(limit) + 1, 0);
  for (const auto& pack : list) {
    if (pack.mass > limit) continue;
    for (int rem = limit; rem >= pack.mass; --rem) {
      int next_val = best[static_cast<size_t>(rem - pack.mass)] + pack.gain;
      if (next_val > best[static_cast<size_t>(rem)]) {
        best[static_cast<size_t>(rem)] = next_val;
      }
    }
  }
  return best[static_cast<size_t>(limit)];
}

int main() {
  logHeader("knapsack", 3);
  std::vector<Pack> packs{{2, 3}, {3, 4}, {4, 5}};
  std::cout << maxProfit(packs, 5) << '\n';
  return 0;
}
