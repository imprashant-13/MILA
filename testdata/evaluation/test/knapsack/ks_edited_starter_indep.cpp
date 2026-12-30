#include <algorithm>
#include <iostream>
#include <vector>

struct Item {
  int weight;
  int value;
};

// Same slightly edited starter, independent recursive memoized solver.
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

static int bestFrom(const std::vector<Item>& list,
                    size_t idx,
                    int room,
                    std::vector<std::vector<int>>& memo) {
  if (idx == list.size() || room <= 0) return 0;
  int& slot = memo[idx][static_cast<size_t>(room)];
  if (slot != -1) return slot;
  int skip = bestFrom(list, idx + 1, room, memo);
  int take = 0;
  if (list[idx].weight <= room) {
    take = list[idx].value + bestFrom(list, idx + 1, room - list[idx].weight, memo);
  }
  slot = std::max(skip, take);
  return slot;
}

int main() {
  int count = 0, cap = 0;
  if (!(std::cin >> count >> cap) || cap < 0) return 0;
  auto list = loadItems(count);
  std::vector<std::vector<int>> memo(list.size(), std::vector<int>(static_cast<size_t>(cap) + 1, -1));
  std::cout << bestFrom(list, 0, cap, memo) << '\n';
  return 0;
}
