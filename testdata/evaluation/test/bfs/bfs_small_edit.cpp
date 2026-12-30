#include <array>
#include <iostream>
#include <queue>
#include <string>
#include <utility>
#include <vector>

static bool inBounds(int r, int c, int rows, int cols) {
  return r >= 0 && r < rows && c >= 0 && c < cols;
}

int shortestGridPath(const std::vector<std::string>& grid, std::pair<int, int> src, std::pair<int, int> dst) {
  const int rows = static_cast<int>(grid.size());
  const int cols = rows > 0 ? static_cast<int>(grid[0].size()) : 0;
  constexpr int unvisited = -2;
  std::vector<std::vector<int>> dist(static_cast<size_t>(rows), std::vector<int>(static_cast<size_t>(cols), unvisited));
  constexpr std::array<int, 4> dr{0, 0, -1, 1};
  constexpr std::array<int, 4> dc{-1, 1, 0, 0};
  std::queue<std::pair<int, int>> q;
  dist[static_cast<size_t>(src.first)][static_cast<size_t>(src.second)] = 0;
  q.push(src);

  while (!q.empty()) {
    auto [r, c] = q.front();
    q.pop();
    if (r == dst.first && c == dst.second) return dist[static_cast<size_t>(r)][static_cast<size_t>(c)];
    for (size_t k = 0; k < 4; ++k) {
      int nr = r + dr[k];
      int nc = c + dc[k];
      if (!inBounds(nr, nc, rows, cols)) continue;
      if (grid[static_cast<size_t>(nr)][static_cast<size_t>(nc)] == '#') continue;
      if (dist[static_cast<size_t>(nr)][static_cast<size_t>(nc)] != unvisited) continue;
      dist[static_cast<size_t>(nr)][static_cast<size_t>(nc)] = dist[static_cast<size_t>(r)][static_cast<size_t>(c)] + 1;
      q.push({nr, nc});
    }
  }
  return -1;
}

int main() {
  int h = 0, w = 0;
  if (!(std::cin >> h >> w) || h <= 0 || w <= 0) return 0;
  std::vector<std::string> grid(static_cast<size_t>(h));
  for (int r = 0; r < h; ++r) std::cin >> grid[static_cast<size_t>(r)];
  std::cout << shortestGridPath(grid, {0, 0}, {h - 1, w - 1}) << '\n';
  return 0;
}
