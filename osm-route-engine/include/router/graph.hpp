#pragma once

#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace router {

struct Node {
  int id = 0;
  double lat = 0.0;
  double lon = 0.0;
};

struct Edge {
  int to = 0;
  double weight = 0.0;  // distance in meters (guaranteed >= Haversine straight-line distance)
};

// Admissible great-circle geodesic distance in meters (Haversine formula).
inline double HaversineMeters(double lat1, double lon1, double lat2, double lon2) {
  constexpr double kEarthRadiusM = 6371000.0;
  constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
  const double dlat = (lat2 - lat1) * kDegToRad;
  const double dlon = (lon2 - lon1) * kDegToRad;
  const double rlat1 = lat1 * kDegToRad;
  const double rlat2 = lat2 * kDegToRad;
  const double sin_dlat = std::sin(dlat * 0.5);
  const double sin_dlon = std::sin(dlon * 0.5);
  const double a = sin_dlat * sin_dlat + std::cos(rlat1) * std::cos(rlat2) * sin_dlon * sin_dlon;
  const double c = 2.0 * std::atan2(std::sqrt(a), std::sqrt(std::max(0.0, 1.0 - a)));
  return kEarthRadiusM * c;
}

class RoadGraph {
 public:
  RoadGraph() = default;

  explicit RoadGraph(size_t num_nodes)
      : nodes_(num_nodes), adj_(num_nodes), rev_adj_(num_nodes) {}

  void SetNode(int id, double lat, double lon) {
    nodes_[id] = Node{id, lat, lon};
  }

  void AddDirectedEdge(int u, int v, double weight) {
    adj_[u].push_back(Edge{v, weight});
    rev_adj_[v].push_back(Edge{u, weight});
    ++edge_count_;
  }

  void AddUndirectedEdge(int u, int v, double weight) {
    AddDirectedEdge(u, v, weight);
    AddDirectedEdge(v, u, weight);
  }

  size_t NodeCount() const { return nodes_.size(); }
  size_t EdgeCount() const { return edge_count_; }
  const Node& GetNode(int id) const { return nodes_[id]; }
  const std::vector<Edge>& OutEdges(int u) const { return adj_[u]; }
  const std::vector<Edge>& InEdges(int u) const { return rev_adj_[u]; }

  // Loads compact text graph:
  // Line 1: <num_nodes> <num_edges>
  // Next num_nodes lines: <lat> <lon>
  // Next num_edges lines: <u> <v> <weight_meters>
  static RoadGraph LoadFromFile(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("Cannot open graph file: " + path);
    size_t n = 0, m = 0;
    in >> n >> m;
    RoadGraph g(n);
    for (size_t i = 0; i < n; ++i) {
      double lat = 0.0, lon = 0.0;
      in >> lat >> lon;
      g.SetNode(static_cast<int>(i), lat, lon);
    }
    for (size_t i = 0; i < m; ++i) {
      int u = 0, v = 0;
      double w = 0.0;
      in >> u >> v >> w;
      g.AddDirectedEdge(u, v, w);
    }
    return g;
  }

  // Generates a deterministic large-scale georeferenced road network (rows x cols intersections)
  // centered on Udaipur, Rajasthan with realistic road curvature & arterial shortcuts.
  static RoadGraph GenerateCityNetwork(int rows, int cols, uint32_t seed = 42) {
    const int n = rows * cols;
    RoadGraph g(static_cast<size_t>(n));
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> jitter(-0.00018, 0.00018);
    std::uniform_real_distribution<double> detour(1.02, 1.25);

    const double base_lat = 24.520;
    const double base_lon = 73.640;
    const double step_lat = 0.00055;  // ~61m per block
    const double step_lon = 0.00060;  // ~60m per block

    for (int r = 0; r < rows; ++r) {
      for (int c = 0; c < cols; ++c) {
        int id = r * cols + c;
        double lat = base_lat + r * step_lat + jitter(rng);
        double lon = base_lon + c * step_lon + jitter(rng);
        g.SetNode(id, lat, lon);
      }
    }

    auto connect = [&](int u, int v, double mult) {
      const auto& nu = g.GetNode(u);
      const auto& nv = g.GetNode(v);
      double dist = HaversineMeters(nu.lat, nu.lon, nv.lat, nv.lon) * mult;
      g.AddUndirectedEdge(u, v, dist);
    };

    for (int r = 0; r < rows; ++r) {
      for (int c = 0; c < cols; ++c) {
        int u = r * cols + c;
        // Arterial corridors every 16 blocks have lower detour factor (~1.01x)
        bool arterial_row = (r % 16 == 0);
        bool arterial_col = (c % 16 == 0);
        if (c + 1 < cols) {
          connect(u, u + 1, arterial_row ? 1.01 : detour(rng));
        }
        if (r + 1 < rows) {
          connect(u, u + cols, arterial_col ? 1.01 : detour(rng));
        }
        // Occasional diagonal connectors (realistic urban roundabouts/bypasses)
        if (r + 1 < rows && c + 1 < cols && ((r + c) % 11 == 0)) {
          connect(u, u + cols + 1, 1.04);
        }
      }
    }
    return g;
  }

 private:
  std::vector<Node> nodes_;
  std::vector<std::vector<Edge>> adj_;
  std::vector<std::vector<Edge>> rev_adj_;
  size_t edge_count_ = 0;
};

}  // namespace router
