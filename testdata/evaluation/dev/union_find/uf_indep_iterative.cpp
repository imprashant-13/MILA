#include <iostream>
#include <vector>

struct UnionFind {
  std::vector<int> data;

  explicit UnionFind(size_t count) : data(count, -1) {}

  size_t root(size_t node) {
    while (data[node] >= 0) {
      size_t parent = static_cast<size_t>(data[node]);
      if (data[parent] >= 0) data[node] = data[parent];
      node = parent;
    }
    return node;
  }

  void merge(size_t left, size_t right) {
    size_t rl = root(left);
    size_t rr = root(right);
    if (rl == rr) return;
    if (data[rl] > data[rr]) std::swap(rl, rr);
    data[rl] += data[rr];
    data[rr] = static_cast<int>(rl);
  }
};

int main() {
  size_t n = 0, ops = 0;
  if (!(std::cin >> n >> ops) || n == 0) return 0;
  UnionFind uf(n);
  while (ops-- > 0) {
    int type = 0;
    size_t u = 0, v = 0;
    std::cin >> type >> u >> v;
    if (type == 0) uf.merge(u, v);
    else std::cout << (uf.root(u) == uf.root(v) ? 1 : 0) << '\n';
  }
  return 0;
}
