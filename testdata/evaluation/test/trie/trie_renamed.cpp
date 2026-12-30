#include <array>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

// Renamed identifiers + comments copy of trie_orig
struct Vertex {
  std::array<int, 26> child{};
  bool is_word = false;

  Vertex() { child.fill(-1); }
};

class PrefixTree {
 public:
  PrefixTree() { pool_.emplace_back(); }

  void add(const std::string& key) {
    int node = 0;
    for (char letter : key) {
      int slot = letter - 'a';
      if (slot < 0 || slot >= 26) continue;
      if (pool_[static_cast<size_t>(node)].child[static_cast<size_t>(slot)] == -1) {
        pool_[static_cast<size_t>(node)].child[static_cast<size_t>(slot)] = static_cast<int>(pool_.size());
        pool_.emplace_back();
      }
      node = pool_[static_cast<size_t>(node)].child[static_cast<size_t>(slot)];
    }
    pool_[static_cast<size_t>(node)].is_word = true;
  }

  bool find(const std::string& key) const {
    int node = 0;
    for (char letter : key) {
      int slot = letter - 'a';
      if (slot < 0 || slot >= 26) return false;
      int target = pool_[static_cast<size_t>(node)].child[static_cast<size_t>(slot)];
      if (target == -1) return false;
      node = target;
    }
    return pool_[static_cast<size_t>(node)].is_word;
  }

 private:
  std::vector<Vertex> pool_;
};

int main() {
  PrefixTree dict;
  int words = 0, queries = 0;
  if (!(std::cin >> words >> queries)) return 0;
  for (int i = 0; i < words; ++i) {
    std::string token;
    std::cin >> token;
    dict.add(token);
  }
  for (int i = 0; i < queries; ++i) {
    std::string token;
    std::cin >> token;
    std::cout << (dict.find(token) ? "YES\n" : "NO\n");
  }
  return 0;
}
