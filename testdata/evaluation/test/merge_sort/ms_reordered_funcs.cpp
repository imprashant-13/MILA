#include <iostream>
#include <vector>

void divideSort(std::vector<int>& data, int lo, int hi);
void stitch(std::vector<int>& data, int lo, int mid, int hi);

void divideSort(std::vector<int>& data, int lo, int hi) {
  if (lo >= hi) return;
  int mid = lo + (hi - lo) / 2;
  divideSort(data, lo, mid);
  divideSort(data, mid + 1, hi);
  stitch(data, lo, mid, hi);
}

int main() {
  int count = 0;
  if (!(std::cin >> count) || count <= 0) return 0;
  std::vector<int> values(static_cast<size_t>(count));
  for (int& v : values) std::cin >> v;
  divideSort(values, 0, count - 1);
  for (int v : values) std::cout << v << ' ';
  std::cout << '\n';
  return 0;
}

void stitch(std::vector<int>& data, int lo, int mid, int hi) {
  std::vector<int> buffer;
  buffer.reserve(static_cast<size_t>(hi - lo + 1));
  int p = lo;
  int q = mid + 1;
  while (p <= mid && q <= hi) {
    if (data[static_cast<size_t>(p)] <= data[static_cast<size_t>(q)]) {
      buffer.push_back(data[static_cast<size_t>(p++)]);
    } else {
      buffer.push_back(data[static_cast<size_t>(q++)]);
    }
  }
  while (p <= mid) buffer.push_back(data[static_cast<size_t>(p++)]);
  while (q <= hi) buffer.push_back(data[static_cast<size_t>(q++)]);
  for (size_t idx = 0; idx < buffer.size(); ++idx) {
    data[static_cast<size_t>(lo) + idx] = buffer[idx];
  }
}
