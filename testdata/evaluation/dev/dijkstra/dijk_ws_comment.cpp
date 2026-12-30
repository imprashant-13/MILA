#include <iostream>
#include <limits>
#include <queue>
#include <utility>
#include <vector>

// Directed weighted edge
struct Edge { int to; int weight; };
using Graph = std::vector<std::vector<Edge>>;

/* Shortest paths from source using a min-heap. */
std::vector<int> dijkstra(const Graph& graph, int source) {
  const int inf = std::numeric_limits<int>::max() / 4;
  std::vector<int> dist(graph.size(), inf);
  using State = std::pair<int, int>;
  std::priority_queue<State, std::vector<State>, std::greater<State>> pq;

  dist[source] = 0; pq.push({0, source});
  while (!pq.empty())
  {
    // Pop best candidate
    auto [d, u] = pq.top();
    pq.pop();
    if (d != dist[u])
      continue;
    for (const auto& edge : graph[u])
    {
      int next_dist = d + edge.weight;
      if (next_dist < dist[edge.to])
      {
        dist[edge.to] = next_dist;
        pq.push({next_dist, edge.to}); // relax
      }
    }
  }
  return dist;
}

int main()
{
  int n = 0; int m = 0;
  if (!(std::cin >> n >> m) || n <= 0)
    return 0;
  Graph graph(static_cast<size_t>(n));
  for (int i = 0; i < m; ++i)
  {
    int u = 0, v = 0, w = 0;
    std::cin >> u >> v >> w;
    if (u >= 0 && u < n && v >= 0 && v < n)
      graph[static_cast<size_t>(u)].push_back({v, w});
  }
  auto result = dijkstra(graph, 0);
  for (int d : result)
    std::cout << d << '\n';
  return 0;
}
