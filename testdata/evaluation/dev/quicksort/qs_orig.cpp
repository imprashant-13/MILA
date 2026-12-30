#include <iostream>
#include <utility>
#include <vector>

int partitionRange(std::vector<int>& arr, int low, int high) {
  int pivot = arr[static_cast<size_t>(high)];
  int store = low;
  for (int idx = low; idx < high; ++idx) {
    if (arr[static_cast<size_t>(idx)] <= pivot) {
      std::swap(arr[static_cast<size_t>(store)], arr[static_cast<size_t>(idx)]);
      ++store;
    }
  }
  std::swap(arr[static_cast<size_t>(store)], arr[static_cast<size_t>(high)]);
  return store;
}

void quickSort(std::vector<int>& arr, int low, int high) {
  if (low >= high) return;
  int pivot_index = partitionRange(arr, low, high);
  quickSort(arr, low, pivot_index - 1);
  quickSort(arr, pivot_index + 1, high);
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
