#include "router/algorithms.hpp"

#include <algorithm>
#include <chrono>
#include <limits>
#include <queue>
#include <utility>

namespace router {

namespace {

using Clock = std::chrono::steady_clock;
constexpr double kInf = std::numeric_limits<double>::infinity();

struct QueueEntry {
  double priority;
  int node;
  bool operator>(const QueueEntry& other) const { return priority > other.priority; }
};

std::vector<int> ReconstructPath(int src, int dst, const std::vector<int>& parent) {
  std::vector<int> path;
  for (int cur = dst; cur != -1; cur = parent[cur]) {
    path.push_back(cur);
    if (cur == src) break;
  }
  std::reverse(path.begin(), path.end());
  return path;
}

}  // namespace

RouteResult RunDijkstra(const RoadGraph& g, int src, int dst) {
  auto t0 = Clock::now();
  const size_t n = g.NodeCount();
  RouteResult res;
  if (src == dst) {
    res.found = true;
    res.path = {src};
    res.nodes_explored = 1;
    res.runtime_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    return res;
  }

  std::vector<double> dist(n, kInf);
  std::vector<int> parent(n, -1);
  std::priority_queue<QueueEntry, std::vector<QueueEntry>, std::greater<QueueEntry>> pq;

  dist[src] = 0.0;
  pq.push({0.0, src});

  while (!pq.empty()) {
    auto [d, u] = pq.top();
    pq.pop();
    if (d > dist[u]) continue;
    ++res.nodes_explored;

    if (u == dst) {
      res.found = true;
      res.distance_m = d;
      res.path = ReconstructPath(src, dst, parent);
      break;
    }

    for (const auto& e : g.OutEdges(u)) {
      double nd = d + e.weight;
      if (nd < dist[e.to]) {
        dist[e.to] = nd;
        parent[e.to] = u;
        pq.push({nd, e.to});
      }
    }
  }

  res.runtime_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
  return res;
}

RouteResult RunBidirectionalDijkstra(const RoadGraph& g, int src, int dst) {
  auto t0 = Clock::now();
  const size_t n = g.NodeCount();
  RouteResult res;
  if (src == dst) {
    res.found = true;
    res.path = {src};
    res.nodes_explored = 1;
    res.runtime_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    return res;
  }

  std::vector<double> dist_f(n, kInf), dist_b(n, kInf);
  std::vector<int> parent_f(n, -1), parent_b(n, -1);
  std::vector<uint8_t> settled_f(n, 0), settled_b(n, 0);

  std::priority_queue<QueueEntry, std::vector<QueueEntry>, std::greater<QueueEntry>> pq_f, pq_b;
  dist_f[src] = 0.0;
  dist_b[dst] = 0.0;
  pq_f.push({0.0, src});
  pq_b.push({0.0, dst});

  double best_mu = kInf;
  int meet_node = -1;

  auto pop_stale = [](auto& pq, const std::vector<double>& dist) {
    while (!pq.empty() && pq.top().priority > dist[pq.top().node]) {
      pq.pop();
    }
  };

  while (!pq_f.empty() && !pq_b.empty()) {
    pop_stale(pq_f, dist_f);
    pop_stale(pq_b, dist_b);
    if (pq_f.empty() || pq_b.empty()) break;

    // Exact stopping condition: no remaining path can beat best_mu
    if (pq_f.top().priority + pq_b.top().priority >= best_mu) {
      break;
    }

    // Expand frontier with smaller minimum key
    if (pq_f.top().priority <= pq_b.top().priority) {
      auto [d, u] = pq_f.top();
      pq_f.pop();
      if (settled_f[u]) continue;
      settled_f[u] = 1;
      ++res.nodes_explored;

      for (const auto& e : g.OutEdges(u)) {
        double nd = d + e.weight;
        if (nd < dist_f[e.to]) {
          dist_f[e.to] = nd;
          parent_f[e.to] = u;
          pq_f.push({nd, e.to});
        }
        if (dist_b[e.to] < kInf && nd + dist_b[e.to] < best_mu) {
          best_mu = nd + dist_b[e.to];
          meet_node = e.to;
        }
      }
      if (settled_b[u] && d + dist_b[u] < best_mu) {
        best_mu = d + dist_b[u];
        meet_node = u;
      }
    } else {
      auto [d, u] = pq_b.top();
      pq_b.pop();
      if (settled_b[u]) continue;
      settled_b[u] = 1;
      ++res.nodes_explored;

      for (const auto& e : g.InEdges(u)) {
        double nd = d + e.weight;
        if (nd < dist_b[e.to]) {
          dist_b[e.to] = nd;
          parent_b[e.to] = u;
          pq_b.push({nd, e.to});
        }
        if (dist_f[e.to] < kInf && dist_f[e.to] + nd < best_mu) {
          best_mu = dist_f[e.to] + nd;
          meet_node = e.to;
        }
      }
      if (settled_f[u] && dist_f[u] + d < best_mu) {
        best_mu = dist_f[u] + d;
        meet_node = u;
      }
    }
  }

  if (meet_node != -1) {
    res.found = true;
    res.distance_m = best_mu;
    std::vector<int> left = ReconstructPath(src, meet_node, parent_f);
    for (int cur = parent_b[meet_node]; cur != -1; cur = parent_b[cur]) {
      left.push_back(cur);
    }
    res.path = std::move(left);
  }

  res.runtime_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
  return res;
}

RouteResult RunAStar(const RoadGraph& g, int src, int dst) {
  auto t0 = Clock::now();
  const size_t n = g.NodeCount();
  RouteResult res;
  if (src == dst) {
    res.found = true;
    res.path = {src};
    res.nodes_explored = 1;
    res.runtime_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    return res;
  }

  const auto& target = g.GetNode(dst);
  std::vector<double> h_cache(n, -1.0);
  auto h = [&](int u) {
    if (h_cache[u] >= 0.0) return h_cache[u];
    const auto& nu = g.GetNode(u);
    double val = HaversineMeters(nu.lat, nu.lon, target.lat, target.lon);
    h_cache[u] = val;
    return val;
  };

  std::vector<double> g_score(n, kInf);
  std::vector<int> parent(n, -1);
  std::vector<uint8_t> closed(n, 0);
  std::priority_queue<QueueEntry, std::vector<QueueEntry>, std::greater<QueueEntry>> pq;

  g_score[src] = 0.0;
  pq.push({h(src), src});

  while (!pq.empty()) {
    auto [f, u] = pq.top();
    pq.pop();
    if (closed[u]) continue;
    closed[u] = 1;
    ++res.nodes_explored;

    if (u == dst) {
      res.found = true;
      res.distance_m = g_score[u];
      res.path = ReconstructPath(src, dst, parent);
      break;
    }

    const double gu = g_score[u];
    for (const auto& e : g.OutEdges(u)) {
      if (closed[e.to]) continue;
      double tentative = gu + e.weight;
      if (tentative < g_score[e.to]) {
        g_score[e.to] = tentative;
        parent[e.to] = u;
        pq.push({tentative + h(e.to), e.to});
      }
    }
  }

  res.runtime_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
  return res;
}

}  // namespace router
