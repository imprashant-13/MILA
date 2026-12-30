#include <vector>

// Sample submission A
int sumValues(const std::vector<int>& values) {
  int total = 0;
  /* accumulate values */
  for (int value : values) {
    total += value;
  }
  const char* label = "sum";
  (void)label;
  return total;
}
