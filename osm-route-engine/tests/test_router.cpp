#include <cassert>
#include <cmath>
#include <iostream>
#include <random>

#include "router/algorithms.hpp"

int main() {
  // 1. Exact agreement across 50 random source-target pairs on georeferenced network
  auto g = router::RoadGraph::GenerateCityNetwork(40, 40, 123);
  std::mt19937 rng(7);
  std::uniform_int_distribution<int> dist(0, static_cast<int>(g.NodeCount()) - 1);

  for (int i = 0; i < 50; ++i) {
    int s = dist(rng);
    int t = dist(rng);
    auto r_d = router::RunDijkstra(g, s, t);
    auto r_b = router::RunBidirectionalDijkstra(g, s, t);
    auto r_a = router::RunAStar(g, s, t);

    assert(r_d.found && r_b.found && r_a.found);
    assert(std::fabs(r_d.distance_m - r_b.distance_m) < 1e-6);
    assert(std::fabs(r_d.distance_m - r_a.distance_m) < 1e-6);
    assert(r_d.path.front() == s && r_d.path.back() == t);
    assert(r_b.path.front() == s && r_b.path.back() == t);
    assert(r_a.path.front() == s && r_a.path.back() == t);
  }
  std::cout << "[PASS] 50 random O-D pairs: Dijkstra == Bidirectional Dijkstra == A* (exact)\n";

  // 2. Unreachable node check
  router::RoadGraph disconnected(4);
  disconnected.SetNode(0, 24.58, 73.68);
  disconnected.SetNode(1, 24.59, 73.69);
  disconnected.SetNode(2, 24.60, 73.70);
  disconnected.SetNode(3, 24.61, 73.71);
  disconnected.AddUndirectedEdge(0, 1, 1600.0);
  disconnected.AddUndirectedEdge(2, 3, 1600.0);
  assert(!router::RunDijkstra(disconnected, 0, 3).found);
  assert(!router::RunBidirectionalDijkstra(disconnected, 0, 3).found);
  assert(!router::RunAStar(disconnected, 0, 3).found);
  std::cout << "[PASS] Unreachable component handling\n";

  // 3. Zero-length self route
  auto self_r = router::RunAStar(g, 10, 10);
  assert(self_r.found && self_r.distance_m == 0.0 && self_r.path.size() == 1);
  std::cout << "[PASS] Self-route handling\n";

  std::cout << "ALL OSM-ROUTE-ENGINE TESTS PASSED!\n";
  return 0;
}
