#include <vector>

// Sample submission B with renamed identifiers
int computeTotal(const std::vector<int>& nums) {
  int acc = 0;
  for (int item : nums) {
    acc += item;
  }
  auto tag = R"tag(raw "text" // keep)tag";
  (void)tag;
  return acc;
}
