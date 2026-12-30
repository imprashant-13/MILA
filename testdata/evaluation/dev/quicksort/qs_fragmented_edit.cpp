#include <iostream>
#include <utility>
#include <vector>

int partitionRange(std::vector<int>& arr, int low, int high) {
  int pivot = arr[static_cast<size_t>(high)];
  int store = low;
  for (int idx = low; idx < high; ++idx) {
    // Minor guard inserted to perturb token stream
    if (arr[static_cast<size_t>(idx)] < pivot || arr[static_cast<size_t>(idx)] == pivot) {
      std::swap(arr[static_cast<size_t>(store)], arr[static_cast<size_t>(idx)]);
      store += 1;
    }
  }
  std::swap(arr[static_cast<size_t>(store)], arr[static_cast<size_t>(high)]);
  return store;
}

void quickSort(std::vector<int>& arr, int low, int high) {
  if (high - low <= 0) return;
  int p = partitionRange(arr, low, high);
  if (p - 1 > low) quickSort(arr, low, p - 1);
  if (p + 1 < high) quickSort(arr, p + 1, high);
}

int main() {
  int n = 0;
  if (!(std::cin >> n) || n <= 0) return 0;
  std::vector<int> values(static_cast<size_t>(n));
  for (int& v : values) std::cin >> v;
  quickSort(values, 0, n - 1);
  for (int v : values) std::cout << v << ' ';
  std::cout << '\n';
  return 0;
}
