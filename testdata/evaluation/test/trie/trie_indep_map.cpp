#include <iostream>
#include <map>
#include <memory>
#include <string>

// Independent pointer-based trie using std::map
struct Node {
  std::map<char, std::unique_ptr<Node>> edges;
  int count = 0;
};

static void addWord(Node* root, const std::string& s) {
  Node* curr = root;
  for (char c : s) {
    auto& edge = curr->edges[c];
    if (!edge) edge = std::make_unique<Node>();
    curr = edge.get();
  }
  curr->count += 1;
}

static bool hasWord(const Node* root, const std::string& s) {
  const Node* curr = root;
  for (char c : s) {
    auto it = curr->edges.find(c);
    if (it == curr->edges.end()) return false;
    curr = it->second.get();
  }
  return curr->count > 0;
}

int main() {
  auto root = std::make_unique<Node>();
  int n = 0;
  if (!(std::cin >> n)) return 0;
  while (n-- > 0) {
    std::string s;
    std::cin >> s;
    addWord(root.get(), s);
  }
  std::string q;
  while (std::cin >> q) {
    std::cout << (hasWord(root.get(), q) ? 1 : 0) << '\n';
  }
  return 0;
}
