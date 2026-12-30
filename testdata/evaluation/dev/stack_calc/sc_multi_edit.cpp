#include <cctype>
#include <iostream>
#include <stack>
#include <string>

long long evalPostfix(const std::string& expr) {
  std::stack<long long> st;
  std::size_t i = 0;
  while (i < expr.size()) {
    char c = expr[i];
    if (std::isspace(static_cast<unsigned char>(c))) { ++i; continue; }
    if (std::isdigit(static_cast<unsigned char>(c))) {
      long long val = 0;
      while (i < expr.size() && std::isdigit(static_cast<unsigned char>(expr[i]))) {
        val = val * 10 + (expr[i] - '0');
        ++i;
      }
      st.push(val);
      continue;
    }
    if (st.size() < 2) {
      std::cerr << "bad expression\n";
      return 0;
    }
    long long rhs = st.top(); st.pop();
    long long lhs = st.top(); st.pop();
    if (c == '+') st.push(lhs + rhs);
    else if (c == '-') st.push(lhs - rhs);
    else if (c == '*') st.push(lhs * rhs);
    else if (c == '/' && rhs != 0) st.push(lhs / rhs);
    else if (c == '%' && rhs != 0) st.push(lhs % rhs);
    ++i;
  }
  return st.empty() ? 0 : st.top();
}

int main() {
  std::string line;
  while (std::getline(std::cin, line)) {
    std::cout << evalPostfix(line) << '\n';
  }
  return 0;
}
