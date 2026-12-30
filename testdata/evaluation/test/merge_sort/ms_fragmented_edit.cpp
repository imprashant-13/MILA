#include <iostream>
#include <vector>

void mergeRanges(std::vector<int>& a, int left, int mid, int right) {
  std::vector<int> tmp;
  tmp.reserve(static_cast<size_t>(right - left + 1));
  int i = left;
  int j = mid + 1;
  while (i <= mid && j <= right) {
    if (a[static_cast<size_t>(i)] < a[static_cast<size_t>(j)]) {
      tmp.push_back(a[static_cast<size_t>(i)]);
      ++i;
    } else {
      tmp.push_back(a[static_cast<size_t>(j)]);
      ++j;
    }
  }
  while (i <= mid) { tmp.push_back(a[static_cast<size_t>(i)]); ++i; }
  while (j <= right) { tmp.push_back(a[static_cast<size_t>(j)]); ++j; }
  for (size_t k = 0; k < tmp.size(); ++k) {
    a[static_cast<size_t>(left) + k] = tmp[k];
  }
}

void mergeSort(std::vector<int>& a, int left, int right) {
  if (right - left <= 0) return;
  int mid = (left + right) / 2;
  mergeSort(a, left, mid);
  mergeSort(a, mid + 1, right);
  mergeRanges(a, left, mid, right);
}

int main() {
  int n = 0;
  if (!(std::cin >> n) || n <= 0) return 0;
  std::vector<int> arr(static_cast<size_t>(n));
  for (int& x : arr) std::cin >> x;
  mergeSort(arr, 0, n - 1);
  for (int x : arr) std::cout << x << ' ';
  std::cout << '\n';
  return 0;
}
