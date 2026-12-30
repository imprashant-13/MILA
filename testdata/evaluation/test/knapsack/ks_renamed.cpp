#include <algorithm>
#include <iostream>
#include <vector>

// Entry representing one candidate object
struct Pack {
  int mass;
  int gain;
};

std::vector<Pack> readPacks(int total) {
  std::vector<Pack> list;
  list.reserve(static_cast<size_t>(total));
  for (int idx = 0; idx < total; ++idx) {
    int m = 0, g = 0;
    std::cin >> m >> g;
    list.push_back({m, g});
  }
  return list;
}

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
  int total = 0;
  int limit = 0;
  if (!(std::cin >> total >> limit) || total < 0 || limit < 0) return 0;
  auto list = readPacks(total);
  std::cout << maxProfit(list, limit) << '\n';
  return 0;
}
