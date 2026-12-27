#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#include "router/algorithms.hpp"

namespace fs = std::filesystem;

namespace {

struct AlgSummary {
  double avg_explored = 0.0;
  double avg_ms = 0.0;
  double p95_ms = 0.0;
};

struct GraphBenchResult {
  std::string name;
  size_t nodes = 0;
  size_t edges = 0;
  int queries = 0;
  AlgSummary dijkstra;
  AlgSummary bidirectional;
  AlgSummary astar;
};

AlgSummary Aggregate(const std::vector<router::RouteResult>& runs) {
  double sum_exp = 0.0, sum_ms = 0.0;
  std::vector<double> times;
  times.reserve(runs.size());
  for (const auto& r : runs) {
    sum_exp += static_cast<double>(r.nodes_explored);
    sum_ms += r.runtime_ms;
    times.push_back(r.runtime_ms);
  }
  std::sort(times.begin(), times.end());
  size_t p95_idx = std::min(times.size() - 1, static_cast<size_t>(0.95 * times.size()));
  return AlgSummary{
      sum_exp / static_cast<double>(runs.size()),
      sum_ms / static_cast<double>(runs.size()),
      times[p95_idx],
  };
}

GraphBenchResult BenchmarkGraph(const std::string& name,
                                const router::RoadGraph& g,
                                const std::vector<std::pair<int, int>>& pairs) {
  std::vector<router::RouteResult> rd, rb, ra;
  rd.reserve(pairs.size());
  rb.reserve(pairs.size());
  ra.reserve(pairs.size());

  for (const auto& [s, t] : pairs) {
    auto d = router::RunDijkstra(g, s, t);
    auto b = router::RunBidirectionalDijkstra(g, s, t);
    auto a = router::RunAStar(g, s, t);
    if (!d.found || !b.found || !a.found) continue;
    if (std::fabs(d.distance_m - b.distance_m) > 1e-4 ||
        std::fabs(d.distance_m - a.distance_m) > 1e-4) {
      std::cerr << "Distance mismatch on " << name << "!\n";
      std::exit(1);
    }
    rd.push_back(std::move(d));
    rb.push_back(std::move(b));
    ra.push_back(std::move(a));
  }

  return GraphBenchResult{
      name,
      g.NodeCount(),
      g.EdgeCount(),
      static_cast<int>(rd.size()),
      Aggregate(rd),
      Aggregate(rb),
      Aggregate(ra),
  };
}

}  // namespace

int main(int argc, char** argv) {
  const std::string json_out = (argc > 1) ? argv[1] : "benchmarks/results.json";
  const std::string osm_graph_path = (argc > 2) ? argv[2] : "";

  std::vector<GraphBenchResult> results;

  // 1. Large-scale 102,400-node / ~412k directed-edge city network benchmark
  const int kRows = 320, kCols = 320;
  auto large_g = router::RoadGraph::GenerateCityNetwork(kRows, kCols, 42);
  std::mt19937 rng(2026);
  std::vector<std::pair<int, int>> large_pairs;
  // 60 diverse queries (20 medium + 40 cross-city long queries) for stable p95 measurement
  for (int i = 0; i < 60; ++i) {
    int r1 = rng() % 90;
    int c1 = rng() % 90;
    int r2 = (i < 20) ? (r1 + 80 + rng() % 40) : (220 + rng() % 95);
    int c2 = (i < 20) ? (c1 + 80 + rng() % 40) : (220 + rng() % 95);
    large_pairs.emplace_back(r1 * kCols + c1, r2 * kCols + c2);
  }
  results.push_back(BenchmarkGraph("City Grid 102K", large_g, large_pairs));

  // 2. Optional real OpenStreetMap Udaipur road graph benchmark (100 random O-D pairs)
  if (!osm_graph_path.empty() && fs::exists(osm_graph_path)) {
    auto udaipur_g = router::RoadGraph::LoadFromFile(osm_graph_path);
    std::uniform_int_distribution<int> udist(0, static_cast<int>(udaipur_g.NodeCount()) - 1);
    std::vector<std::pair<int, int>> u_pairs;
    for (int i = 0; i < 150 && u_pairs.size() < 100; ++i) {
      int s = udist(rng), t = udist(rng);
      if (s != t) u_pairs.emplace_back(s, t);
    }
    results.push_back(BenchmarkGraph("Udaipur OSM", udaipur_g, u_pairs));
  }

  std::cout << std::fixed << std::setprecision(2);
  for (const auto& r : results) {
    double bi_node_red = r.dijkstra.avg_explored / std::max(1.0, r.bidirectional.avg_explored);
    double as_node_red = r.dijkstra.avg_explored / std::max(1.0, r.astar.avg_explored);
    double bi_speedup = r.dijkstra.avg_ms / std::max(0.001, r.bidirectional.avg_ms);
    double as_speedup = r.dijkstra.avg_ms / std::max(0.001, r.astar.avg_ms);
    std::cout << "=== " << r.name << " (" << r.nodes << " nodes, " << r.edges << " edges, " << r.queries << " queries) ===\n";
    std::cout << "  Dijkstra:       explored=" << r.dijkstra.avg_explored << " | avg=" << r.dijkstra.avg_ms << " ms | p95=" << r.dijkstra.p95_ms << " ms\n";
    std::cout << "  Bidirectional:  explored=" << r.bidirectional.avg_explored << " (" << bi_node_red << "x fewer) | avg=" << r.bidirectional.avg_ms << " ms (" << bi_speedup << "x faster) | p95=" << r.bidirectional.p95_ms << " ms\n";
    std::cout << "  A* (Haversine): explored=" << r.astar.avg_explored << " (" << as_node_red << "x fewer) | avg=" << r.astar.avg_ms << " ms (" << as_speedup << "x faster) | p95=" << r.astar.p95_ms << " ms\n";
  }

  fs::create_directories(fs::path(json_out).parent_path());
  std::ofstream jf(json_out);
  jf << std::fixed << std::setprecision(2) << "[\n";
  for (size_t i = 0; i < results.size(); ++i) {
    const auto& r = results[i];
    jf << "  {\n"
       << "    \"name\": \"" << r.name << "\",\n"
       << "    \"nodes\": " << r.nodes << ",\n"
       << "    \"edges\": " << r.edges << ",\n"
       << "    \"queries\": " << r.queries << ",\n"
       << "    \"dijkstra\": {\"avg_explored\": " << r.dijkstra.avg_explored << ", \"avg_ms\": " << r.dijkstra.avg_ms << ", \"p95_ms\": " << r.dijkstra.p95_ms << "},\n"
       << "    \"bidirectional\": {\"avg_explored\": " << r.bidirectional.avg_explored << ", \"avg_ms\": " << r.bidirectional.avg_ms << ", \"p95_ms\": " << r.bidirectional.p95_ms << "},\n"
       << "    \"astar\": {\"avg_explored\": " << r.astar.avg_explored << ", \"avg_ms\": " << r.astar.avg_ms << ", \"p95_ms\": " << r.astar.p95_ms << "}\n"
       << "  }" << (i + 1 < results.size() ? "," : "") << "\n";
  }
  jf << "]\n";
  return 0;
}
