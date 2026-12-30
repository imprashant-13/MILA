#include <iostream>
#include <limits>
#include <queue>
#include <utility>
#include <vector>

struct Arc {
  int dst;
  int len;
};

using Net = std::vector<std::vector<Arc>>;

std::vector<int> shortestPaths(const Net& net, int start) {
  const int huge = std::numeric_limits<int>::max() / 4;
  std::vector<int> cost(net.size(), huge);
  using Node = std::pair<int, int>;
  std::priority_queue<Node, std::vector<Node>, std::greater<Node>> heap;
  cost[start] = 0;
  heap.push({0, start});

  while (!heap.empty()) {
    auto [cur, idx] = heap.top();
    heap.pop();
    if (cur != cost[idx]) continue;
    for (const auto& arc : net[idx]) {
      int cand = cur + arc.len;
      if (cand < cost[arc.dst]) {
        cost[arc.dst] = cand;
        heap.push({cand, arc.dst});
      }
    }
  }
  return cost;
}

int main() {
  int verts = 0;
  int edges = 0;
  if (!(std::cin >> verts >> edges) || verts <= 0) return 0;
  Net net(static_cast<size_t>(verts));
  for (int k = 0; k < edges; ++k) {
    int a = 0, b = 0, c = 0;
    std::cin >> a >> b >> c;
    if (a >= 0 && a < verts && b >= 0 && b < verts) {
      net[static_cast<size_t>(a)].push_back({b, c});
    }
  }
  auto out = shortestPaths(net, 0);
  for (int c : out) std::cout << c << '\n';
  return 0;
}
