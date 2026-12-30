#include <algorithm>
#include <deque>
#include <iostream>
#include <vector>

struct PathResult {
  int length;
  std::vector<int> nodes;
};

PathResult bfsWithPath(const std::vector<std::vector<int>>& adj, int start, int goal) {
  std::vector<int> parent(adj.size(), -1);
  std::vector<bool> seen(adj.size(), false);
  std::deque<int> frontier;
  seen[static_cast<size_t>(start)] = true;
  frontier.push_back(start);

  bool reached = false;
  while (!frontier.empty()) {
    int node = frontier.front();
    frontier.pop_front();
    if (node == goal) { reached = true; break; }
    for (int neighbor : adj[static_cast<size_t>(node)]) {
      if (!seen[static_cast<size_t>(neighbor)]) {
        seen[static_cast<size_t>(neighbor)] = true;
        parent[static_cast<size_t>(neighbor)] = node;
        frontier.push_back(neighbor);
      }
    }
  }

  if (!reached) return {-1, {}};
  std::vector<int> trail;
  for (int cur = goal; cur != -1; cur = parent[static_cast<size_t>(cur)]) {
    trail.push_back(cur);
  }
  std::reverse(trail.begin(), trail.end());
  return {static_cast<int>(trail.size()) - 1, trail};
}

int main() {
  int n = 0, e = 0, s = 0, t = 0;
  if (!(std::cin >> n >> e >> s >> t) || n <= 0) return 0;
  std::vector<std::vector<int>> adj(static_cast<size_t>(n));
  for (int i = 0; i < e; ++i) {
    int u = 0, v = 0;
    std::cin >> u >> v;
    adj[static_cast<size_t>(u)].push_back(v);
    adj[static_cast<size_t>(v)].push_back(u);
  }
  auto res = bfsWithPath(adj, s, t);
  std::cout << res.length << '\n';
  return 0;
}
