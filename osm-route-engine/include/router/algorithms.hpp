#pragma once

#include <vector>

#include "router/graph.hpp"

namespace router {

struct RouteResult {
  bool found = false;
  double distance_m = 0.0;
  size_t nodes_explored = 0;
  double runtime_ms = 0.0;
  std::vector<int> path;
};

RouteResult RunDijkstra(const RoadGraph& g, int src, int dst);
RouteResult RunBidirectionalDijkstra(const RoadGraph& g, int src, int dst);
RouteResult RunAStar(const RoadGraph& g, int src, int dst);

}  // namespace router
