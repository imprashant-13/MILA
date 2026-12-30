#include <iostream>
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
