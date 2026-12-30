#include <iostream>
#include <sstream>
#include <vector>

// Independent token-based evaluator using std::istringstream and switch
int main() {
  std::string input;
  if (!std::getline(std::cin, input)) return 0;
  std::istringstream stream(input);
  std::string tok;
  std::vector<long long> memory;

  while (stream >> tok) {
    if (tok == "+" || tok == "-" || tok == "*" || tok == "/") {
      if (memory.size() < 2) {
        std::cerr << "underflow\n";
        return 1;
      }
      long long b = memory.back(); memory.pop_back();
      long long a = memory.back(); memory.pop_back();
      switch (tok[0]) {
        case '+': memory.push_back(a + b); break;
        case '-': memory.push_back(a - b); break;
        case '*': memory.push_back(a * b); break;
        case '/':
          if (b == 0) return 1;
          memory.push_back(a / b);
          break;
      }
    } else {
      memory.push_back(std::stoll(tok));
    }
  }
  std::cout << (memory.empty() ? 0 : memory.back()) << '\n';
  return 0;
}
