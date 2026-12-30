#include <algorithm>
#include <iomanip>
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

double fractionalGreedy(std::vector<Item> items, double budget) {
  std::sort(items.begin(), items.end(), [](const Item& lhs, const Item& rhs) {
    double r1 = lhs.weight > 0 ? static_cast<double>(lhs.value) / lhs.weight : 0.0;
    double r2 = rhs.weight > 0 ? static_cast<double>(rhs.value) / rhs.weight : 0.0;
    return r1 > r2;
  });
  double gained = 0.0;
  for (const auto& entry : items) {
    if (budget <= 0.0 || entry.weight <= 0) continue;
    double take = entry.weight < budget ? static_cast<double>(entry.weight) : budget;
    gained += take * (static_cast<double>(entry.value) / entry.weight);
    budget -= take;
  }
  return gained;
}

int main() {
  int n = 0;
  double budget = 0.0;
  if (!(std::cin >> n >> budget) || n < 0) return 0;
  auto items = loadItems(n);
  std::cout << std::fixed << std::setprecision(2) << fractionalGreedy(items, budget) << '\n';
  return 0;
}
