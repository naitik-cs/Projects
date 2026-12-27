# OSM Route Engine — City Road-Network Routing Engine (C++17 + Live Map)

A C++17 shortest-path routing engine and interactive Leaflet visualizer built on **real OpenStreetMap road data (Udaipur, Rajasthan)** and benchmarked on a **synthetic 320×320 jittered urban grid (102,400 nodes / 426,822 bidirectional edges)**.

## Implemented Algorithms (`src/algorithms.cpp`)

1. **Standard Dijkstra:** Binary min-heap priority queue with early target-settlement termination.
2. **Bidirectional Dijkstra:** Dual forward/reverse adjacency search with exact stopping condition ($\min Q_f + \min Q_b \ge \mu$).
3. **A\* Search (Cached Haversine Heuristic):** Admissible great-circle geodesic heuristic $h(u, t)$ cached per vertex during each query to avoid redundant trigonometric evaluations while guaranteeing exact optimal paths.

## Measured Benchmarks (`g++ -std=c++17 -O3`)

All three algorithms are verified to produce **exact shortest-path equivalence (`< 1e-6 m` floating-point tolerance)** across 50 randomized origin-destination pairs (`tests/test_router.cpp`). Road edges are modeled as an **undirected bidirectional graph** (OSM `oneway` restrictions are not currently modeled).

| Road Network | Algorithm | Avg Nodes Explored | Avg Latency | p95 Latency | Search Reduction / Speedup |
| :--- | :--- | ---: | ---: | ---: | :--- |
| **Real Udaipur OSM** (5,447 nodes / 12,222 edges, 100 queries) | Standard Dijkstra | 2,645 | 0.12 ms | 0.25 ms | 1.00× |
| **Real Udaipur OSM** (5,447 nodes / 12,222 edges, 100 queries) | Bidirectional Dijkstra | 1,696 | 0.09 ms | 0.19 ms | 1.56× fewer (**1.34× faster**) |
| **Real Udaipur OSM** (5,447 nodes / 12,222 edges, 100 queries) | **A\* (Cached Haversine)** | **704** | **0.06 ms** | **0.20 ms** | **3.76× fewer (1.99× faster)** |
| **Synthetic 102K Grid** (102,400 nodes / 426,822 edges, 60 queries) | Standard Dijkstra | 76,335 | 6.95 ms | 9.90 ms | 1.00× |
| **Synthetic 102K Grid** (102,400 nodes / 426,822 edges, 60 queries) | Bidirectional Dijkstra | 64,861 | 7.72 ms | 10.68 ms | 1.18× fewer (`0.90×`, dual-heap overhead) |
| **Synthetic 102K Grid** (102,400 nodes / 426,822 edges, 60 queries) | **A\* (Cached Haversine)** | **38,614** | **6.11 ms** | **11.23 ms** | **1.98× fewer (1.14× faster)** |

![OSM Route Engine Benchmark Results](benchmarks/routing_benchmark.png)

## Live Interactive Visualizer

- **Live Demo:** [naitik-cs.github.io/assets/demos/osm-route-engine/](https://naitik-cs.github.io/assets/demos/osm-route-engine/)
- Click any two intersections on the real Udaipur map to compare explored nodes and optimal shortest paths across Dijkstra, Bidirectional Dijkstra, and A\*.

## Quick Start

```bash
make test    # Verifies exact shortest-path equivalence (< 1e-6 m) across 50 random O-D pairs + edge cases
make bench   # Runs -O3 benchmarks on 102K synthetic grid (60q) + real Udaipur OSM road graph (100q)
```
