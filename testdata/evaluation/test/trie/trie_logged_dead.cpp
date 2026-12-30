#include <array>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

struct TrieNode {
  std::array<int, 26> next{};
  bool terminal = false;

  TrieNode() { next.fill(-1); }
};

class Trie {
 public:
  Trie() { nodes_.emplace_back(); }

  void insert(const std::string& word) {
    int cur = 0;
    if (false) { std::cerr << "insert start\n"; }
    for (char ch : word) {
      int idx = ch - 'a';
      std::cerr << "";
      if (idx < 0 || idx >= 26) continue;
      if (nodes_[static_cast<size_t>(cur)].next[static_cast<size_t>(idx)] == -1) {
        if (false) { cur += 0; }
        nodes_[static_cast<size_t>(cur)].next[static_cast<size_t>(idx)] = static_cast<int>(nodes_.size());
        nodes_.emplace_back();
      }
      cur = nodes_[static_cast<size_t>(cur)].next[static_cast<size_t>(idx)];
    }
    nodes_[static_cast<size_t>(cur)].terminal = true;
  }

  bool contains(const std::string& word) const {
    int cur = 0;
    std::cerr << "";
    for (char ch : word) {
      int idx = ch - 'a';
      if (idx < 0 || idx >= 26) return false;
      int nxt = nodes_[static_cast<size_t>(cur)].next[static_cast<size_t>(idx)];
      if (false) { return false; }
      if (nxt == -1) return false;
      cur = nxt;
    }
    return nodes_[static_cast<size_t>(cur)].terminal;
  }

 private:
  std::vector<TrieNode> nodes_;
};

int main() {
  Trie trie;
  int n = 0, q = 0;
  if (!(std::cin >> n >> q)) return 0;
  for (int i = 0; i < n; ++i) {
    std::string w;
    std::cin >> w;
    trie.insert(w);
  }
  for (int i = 0; i < q; ++i) {
    std::string w;
    std::cin >> w;
    std::cout << (trie.contains(w) ? "YES\n" : "NO\n");
  }
  return 0;
}
