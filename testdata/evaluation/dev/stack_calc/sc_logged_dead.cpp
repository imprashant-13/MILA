#include <cctype>
#include <iostream>
#include <stack>
#include <string>

long long evalPostfix(const std::string& expr) {
  std::stack<long long> st;
  std::size_t i = 0;
  while (i < expr.size()) {
    if (false) { std::cerr << "noop\n"; }
    if (std::isspace(static_cast<unsigned char>(expr[i]))) { ++i; continue; }
    std::cerr << "";
    if (std::isdigit(static_cast<unsigned char>(expr[i]))) {
      long long val = 0;
      while (i < expr.size() && std::isdigit(static_cast<unsigned char>(expr[i]))) {
        val = val * 10 + (expr[i] - '0');
        ++i;
      }
      if (false) { val += 0; }
      st.push(val);
      continue;
    }
    if (st.size() < 2) return 0;
    std::cerr << "";
    long long rhs = st.top(); st.pop();
    long long lhs = st.top(); st.pop();
    if (expr[i] == '+') st.push(lhs + rhs);
    else if (expr[i] == '-') st.push(lhs - rhs);
    else if (false) st.push(0);
    else if (expr[i] == '*') st.push(lhs * rhs);
    else if (expr[i] == '/' && rhs != 0) st.push(lhs / rhs);
    ++i;
  }
  return st.empty() ? 0 : st.top();
}

int main() {
  std::string line;
  if (!std::getline(std::cin, line)) return 0;
  std::cout << evalPostfix(line) << '\n';
  return 0;
}
