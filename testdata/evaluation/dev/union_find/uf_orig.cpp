#include <iostream>
#include <numeric>
#include <vector>

class DisjointSet {
 public:
  explicit DisjointSet(int n) : parent_(static_cast<size_t>(n)), rank_(static_cast<size_t>(n), 0) {
    std::iota(parent_.begin(), parent_.end(), 0);
  }

  int find(int x) {
    if (parent_[static_cast<size_t>(x)] != x) {
      parent_[static_cast<size_t>(x)] = find(parent_[static_cast<size_t>(x)]);
    }
    return parent_[static_cast<size_t>(x)];
  }

  bool unite(int a, int b) {
    a = find(a);
    b = find(b);
    if (a == b) return false;
    if (rank_[static_cast<size_t>(a)] < rank_[static_cast<size_t>(b)]) std::swap(a, b);
    parent_[static_cast<size_t>(b)] = a;
    if (rank_[static_cast<size_t>(a)] == rank_[static_cast<size_t>(b)]) ++rank_[static_cast<size_t>(a)];
    return true;
  }

 private:
  std::vector<int> parent_;
  std::vector<int> rank_;
};

int main() {
  int n = 0, q = 0;
  if (!(std::cin >> n >> q) || n <= 0) return 0;
  DisjointSet dsu(n);
  for (int i = 0; i < q; ++i) {
    char op = 'u';
    int a = 0, b = 0;
    std::cin >> op >> a >> b;
    if (op == 'u') dsu.unite(a, b);
    else std::cout << (dsu.find(a) == dsu.find(b) ? "YES\n" : "NO\n");
  }
  return 0;
}
