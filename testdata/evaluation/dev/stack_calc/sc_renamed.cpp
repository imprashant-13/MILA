#include <cctype>
#include <iostream>
#include <stack>
#include <string>

// Renamed variables + comments + whitespace tweaks
long long computeRpn(const std::string& line) {
  std::stack<long long> operands;
  std::size_t pos = 0;
  while (pos < line.size()) {
    if (std::isspace(static_cast<unsigned char>(line[pos]))) {
      ++pos;
      continue;
    }
    if (std::isdigit(static_cast<unsigned char>(line[pos]))) {
      long long num = 0;
      while (pos < line.size() && std::isdigit(static_cast<unsigned char>(line[pos]))) {
        num = num * 10 + (line[pos] - '0');
        ++pos;
      }
      operands.push(num);
      continue;
    }
    if (operands.size() < 2) return 0;
    long long right = operands.top();
    operands.pop();
    long long left = operands.top();
    operands.pop();
    if (line[pos] == '+') operands.push(left + right);
    else if (line[pos] == '-') operands.push(left - right);
    else if (line[pos] == '*') operands.push(left * right);
    else if (line[pos] == '/' && right != 0) operands.push(left / right);
    ++pos;
  }
  return operands.empty() ? 0 : operands.top();
}

int main() {
  std::string text;
  if (!std::getline(std::cin, text)) return 0;
  std::cout << computeRpn(text) << '\n';
  return 0;
}
