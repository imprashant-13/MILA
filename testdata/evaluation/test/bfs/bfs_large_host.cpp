#include <algorithm>
#include <array>
#include <iostream>
#include <queue>
#include <string>
#include <utility>
#include <vector>

struct Command {
  std::string op;
  int row;
  int col;
  char tile;
};

static std::vector<std::string> createBoard(int h, int w) {
  return std::vector<std::string>(static_cast<size_t>(h), std::string(static_cast<size_t>(w), '.'));
}

static void applyCommand(std::vector<std::string>& board, const Command& cmd) {
  const int h = static_cast<int>(board.size());
  const int w = h > 0 ? static_cast<int>(board[0].size()) : 0;
  if (cmd.row < 0 || cmd.row >= h || cmd.col < 0 || cmd.col >= w) return;
  if (cmd.op == "set") board[static_cast<size_t>(cmd.row)][static_cast<size_t>(cmd.col)] = cmd.tile;
  if (cmd.op == "clear") board[static_cast<size_t>(cmd.row)][static_cast<size_t>(cmd.col)] = '.';
}

static int countWalls(const std::vector<std::string>& board) {
  int total = 0;
  for (const auto& row : board) {
    for (char cell : row) {
      if (cell == '#') ++total;
    }
  }
  return total;
}

static void mirrorHorizontally(std::vector<std::string>& board) {
  for (auto& row : board) {
    std::reverse(row.begin(), row.end());
  }
}

static void printBoard(const std::vector<std::string>& board) {
  for (const auto& row : board) {
    std::cout << row << '\n';
  }
}

static int findFirstOpen(const std::vector<std::string>& board) {
  for (size_t r = 0; r < board.size(); ++r) {
    for (size_t c = 0; c < board[r].size(); ++c) {
      if (board[r][c] == '.') return static_cast<int>(r * board[r].size() + c);
    }
  }
  return -1;
}

static std::vector<Command> sampleScript() {
  return {
      {"set", 1, 1, '#'},
      {"set", 1, 2, '#'},
      {"set", 2, 2, '#'},
      {"clear", 1, 2, '.'},
  };
}

// Copied and renamed BFS embedded inside a much larger simulator host (~3.5x size).
int traceEscapeSteps(const std::vector<std::string>& map, std::pair<int, int> start, std::pair<int, int> goal) {
  const int height = static_cast<int>(map.size());
  const int width = height > 0 ? static_cast<int>(map[0].size()) : 0;
  std::vector<std::vector<int>> steps(static_cast<size_t>(height), std::vector<int>(static_cast<size_t>(width), -1));
  constexpr std::array<int, 4> dy{-1, 1, 0, 0};
  constexpr std::array<int, 4> dx{0, 0, -1, 1};
  std::queue<std::pair<int, int>> frontier;
  steps[static_cast<size_t>(start.first)][static_cast<size_t>(start.second)] = 0;
  frontier.push(start);

  while (!frontier.empty()) {
    auto [y, x] = frontier.front();
    frontier.pop();
    if (y == goal.first && x == goal.second) return steps[static_cast<size_t>(y)][static_cast<size_t>(x)];
    for (size_t dir = 0; dir < 4; ++dir) {
      int ny = y + dy[dir];
      int nx = x + dx[dir];
      if (ny < 0 || ny >= height || nx < 0 || nx >= width) continue;
      if (map[static_cast<size_t>(ny)][static_cast<size_t>(nx)] == '#') continue;
      if (steps[static_cast<size_t>(ny)][static_cast<size_t>(nx)] != -1) continue;
      steps[static_cast<size_t>(ny)][static_cast<size_t>(nx)] = steps[static_cast<size_t>(y)][static_cast<size_t>(x)] + 1;
      frontier.push({ny, nx});
    }
  }
  return -1;
}

int main() {
  auto board = createBoard(5, 6);
  for (const auto& cmd : sampleScript()) applyCommand(board, cmd);
  mirrorHorizontally(board);
  printBoard(board);
  std::cout << "walls=" << countWalls(board)
            << " open=" << findFirstOpen(board)
            << " escape=" << traceEscapeSteps(board, {0, 0}, {4, 5}) << '\n';
  return 0;
}
