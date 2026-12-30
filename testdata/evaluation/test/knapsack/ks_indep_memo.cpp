#include <algorithm>
#include <iostream>
#include <utility>
#include <vector>

class MemoSolver {
 public:
  MemoSolver(std::vector<int> w, std::vector<int> v, int cap)
      : weights_(std::move(w)),
        values_(std::move(v)),
        cache_(weights_.size(), std::vector<int>(static_cast<size_t>(cap) + 1, -1)) {}

  int run(size_t idx, int room) {
    if (idx == weights_.size() || room <= 0) return 0;
    int& slot = cache_[idx][static_cast<size_t>(room)];
    if (slot != -1) return slot;
    int skip = run(idx + 1, room);
    int take = 0;
    if (weights_[idx] <= room) {
      take = values_[idx] + run(idx + 1, room - weights_[idx]);
    }
    slot = std::max(skip, take);
    return slot;
  }

 private:
  std::vector<int> weights_;
  std::vector<int> values_;
  std::vector<std::vector<int>> cache_;
};

int main() {
  int n = 0, cap = 0;
  if (!(std::cin >> n >> cap) || n < 0 || cap < 0) return 0;
  std::vector<int> w(static_cast<size_t>(n)), v(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) std::cin >> w[static_cast<size_t>(i)] >> v[static_cast<size_t>(i)];
  MemoSolver solver(std::move(w), std::move(v), cap);
  std::cout << solver.run(0, cap) << '\n';
  return 0;
}
