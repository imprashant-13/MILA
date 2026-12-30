#include <deque>
#include <iostream>
#include <tuple>
#include <vector>

static constexpr long long kInf = (1LL << 60);

int main() {
  std::ios::sync_with_stdio(false);
  std::cin.tie(nullptr);

  int vertices = 0, links = 0;
  if (!(std::cin >> vertices >> links) || vertices <= 0) return 0;
  std::vector<std::tuple<int, int, long long>> arcs;
  arcs.reserve(static_cast<size_t>(links));
  for (int step = 0; step < links; ++step) {
    int from = 0, dest = 0;
    long long wt = 0;
    std::cin >> from >> dest >> wt;
    arcs.emplace_back(from, dest, wt);
  }

  std::vector<long long> best(static_cast<size_t>(vertices), kInf);
  std::vector<std::vector<std::pair<int, long long>>> adj(static_cast<size_t>(vertices));
  for (const auto& [from, dest, wt] : arcs) {
    if (from >= 0 && from < vertices && dest >= 0 && dest < vertices) {
      adj[static_cast<size_t>(from)].push_back({dest, wt});
    }
  }

  std::deque<int> work;
  std::vector<bool> queued(static_cast<size_t>(vertices), false);
  best[0] = 0;
  work.push_back(0);
  queued[0] = true;

  while (!work.empty()) {
    int curr = work.front();
    work.pop_front();
    queued[static_cast<size_t>(curr)] = false;
    for (const auto& [nxt, wt] : adj[static_cast<size_t>(curr)]) {
      long long trial = best[static_cast<size_t>(curr)] + wt;
      if (trial < best[static_cast<size_t>(nxt)]) {
        best[static_cast<size_t>(nxt)] = trial;
        if (!queued[static_cast<size_t>(nxt)]) {
          work.push_back(nxt);
          queued[static_cast<size_t>(nxt)] = true;
        }
      }
    }
  }

  for (long long val : best) std::cout << val << ' ';
  std::cout << '\n';
  return 0;
}
