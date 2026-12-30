#include <array>
#include <iostream>
#include <queue>
#include <string>
#include <utility>
#include <vector>

static std::vector<std::string> makeCorridorMaze(int rows, int cols) {
  std::vector<std::string> maze(static_cast<size_t>(rows), std::string(static_cast<size_t>(cols), '#'));
  for (int r = 0; r < rows; ++r) {
    for (int c = 0; c < cols; ++c) {
      if (r % 2 == 0 || c == 0 || c == cols - 1) {
        maze[static_cast<size_t>(r)][static_cast<size_t>(c)] = '.';
      }
    }
  }
  return maze;
}

static void renderMaze(const std::vector<std::string>& maze) {
  for (const auto& line : maze) std::cout << line << '\n';
}

int shortestGridPath(const std::vector<std::string>& grid, std::pair<int, int> src, std::pair<int, int> dst) {
  const int rows = static_cast<int>(grid.size());
  const int cols = rows > 0 ? static_cast<int>(grid[0].size()) : 0;
  std::vector<std::vector<int>> dist(static_cast<size_t>(rows), std::vector<int>(static_cast<size_t>(cols), -1));
  constexpr std::array<int, 4> dr{-1, 1, 0, 0};
  constexpr std::array<int, 4> dc{0, 0, -1, 1};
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
      if (nr < 0 || nr >= rows || nc < 0 || nc >= cols) continue;
      if (grid[static_cast<size_t>(nr)][static_cast<size_t>(nc)] == '#') continue;
      if (dist[static_cast<size_t>(nr)][static_cast<size_t>(nc)] != -1) continue;
      dist[static_cast<size_t>(nr)][static_cast<size_t>(nc)] = dist[static_cast<size_t>(r)][static_cast<size_t>(c)] + 1;
      q.push({nr, nc});
    }
  }
  return -1;
}

int main() {
  int h = 5, w = 7;
  auto maze = makeCorridorMaze(h, w);
  renderMaze(maze);
  std::cout << "dist=" << shortestGridPath(maze, {0, 0}, {h - 1, w - 1}) << '\n';
  return 0;
}
