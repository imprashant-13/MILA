#include <algorithm>
#include <iostream>
#include <limits>
#include <queue>
#include <string>
#include <utility>
#include <vector>

struct Edge {
  int to;
  int weight;
};

using Graph = std::vector<std::vector<Edge>>;

struct TaskItem {
  int id;
  int priority;
  std::string name;
};

static void printTaskSummary(const std::vector<TaskItem>& tasks) {
  int total_priority = 0;
  for (const auto& t : tasks) {
    total_priority += t.priority;
    std::cout << t.id << ":" << t.name << "(" << t.priority << ")\n";
  }
  std::cout << "total_priority=" << total_priority << '\n';
}

static std::vector<TaskItem> filterUrgent(const std::vector<TaskItem>& tasks, int min_prio) {
  std::vector<TaskItem> out;
  for (const auto& t : tasks) {
    if (t.priority >= min_prio) out.push_back(t);
  }
  std::sort(out.begin(), out.end(), [](const TaskItem& a, const TaskItem& b) {
    return a.priority > b.priority;
  });
  return out;
}

static int computeBacklogLoad(const std::vector<TaskItem>& tasks, int cap) {
  int load = 0;
  for (const auto& t : tasks) {
    if (load + t.priority > cap) break;
    load += t.priority;
  }
  return load;
}

static void renderTimeline(const std::vector<TaskItem>& tasks) {
  int clock = 0;
  for (const auto& t : tasks) {
    std::cout << "[" << clock << ".." << (clock + t.priority) << "] " << t.name << '\n';
    clock += t.priority;
  }
}

static int findByName(const std::vector<TaskItem>& tasks, const std::string& target) {
  for (const auto& t : tasks) {
    if (t.name == target) return t.id;
  }
  return -1;
}

static void rebalancePriorities(std::vector<TaskItem>& tasks, int boost) {
  for (auto& t : tasks) {
    if (t.priority < 5) t.priority += boost;
  }
}

static double averagePriority(const std::vector<TaskItem>& tasks) {
  if (tasks.empty()) return 0.0;
  double sum = 0.0;
  for (const auto& t : tasks) sum += t.priority;
  return sum / static_cast<double>(tasks.size());
}

// Copied and renamed Dijkstra embedded inside a much larger host program (~3.5x size).
std::vector<int> computeMinLatency(const Graph& net, int origin) {
  const int inf = std::numeric_limits<int>::max() / 4;
  std::vector<int> cost(net.size(), inf);
  using Entry = std::pair<int, int>;
  std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> heap;
  cost[origin] = 0;
  heap.push({0, origin});

  while (!heap.empty()) {
    auto [cur, node] = heap.top();
    heap.pop();
    if (cur != cost[node]) continue;
    for (const auto& link : net[node]) {
      int cand = cur + link.weight;
      if (cand < cost[link.to]) {
        cost[link.to] = cand;
        heap.push({cand, link.to});
      }
    }
  }
  return cost;
}

int main() {
  std::vector<TaskItem> tasks{
      {1, 3, "fetch"}, {2, 8, "compile"}, {3, 2, "lint"}, {4, 6, "link"}, {5, 9, "deploy"}};
  rebalancePriorities(tasks, 1);
  auto urgent = filterUrgent(tasks, 5);
  printTaskSummary(urgent);
  renderTimeline(urgent);
  std::cout << "load=" << computeBacklogLoad(urgent, 20)
            << " avg=" << averagePriority(tasks)
            << " found=" << findByName(tasks, "link") << '\n';

  Graph g(4);
  g[0].push_back({1, 2});
  g[1].push_back({2, 3});
  g[0].push_back({3, 10});
  g[2].push_back({3, 1});
  auto dist = computeMinLatency(g, 0);
  std::cout << "min_latency=" << dist[3] << '\n';
  return 0;
}
