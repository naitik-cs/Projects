# OSM Route Engine — High-Performance City Road-Network Routing Engine (C++17)

A high-speed C++17 shortest-path routing engine and interactive Leaflet visualizer built on **real OpenStreetMap road data (Udaipur, Rajasthan)** and benchmarked up to **102,400 nodes / 426,822 directed edges**.

## Implemented Algorithms (`src/algorithms.cpp`)

1. **Standard Dijkstra:** Binary min-heap priority queue with early target-settlement termination.
2. **Bidirectional Dijkstra:** Dual forward/reverse adjacency search with exact stopping condition ($\min Q_f + \min Q_b \ge \mu$).
3. **A\* Search (Haversine Heuristic):** Admissible great-circle geodesic heuristic $h(u, t)$ guaranteeing exact optimal routes while sharply pruning search space.

## Measured Benchmarks (`g++ -std=c++17 -O3`)

| Road Network | Algorithm | Avg Nodes Explored | Avg Latency | p95 Latency | Node Reduction |
| :--- | :--- | ---: | ---: | ---: | ---: |
| **Udaipur OSM** (5,447 nodes / 12,222 edges) | Standard Dijkstra | 2,889 | 0.15 ms | 0.30 ms | 1.00× |
| **Udaipur OSM** (5,447 nodes / 12,222 edges) | Bidirectional Dijkstra | 2,022 | 0.12 ms | 0.21 ms | 1.43× |
| **Udaipur OSM** (5,447 nodes / 12,222 edges) | **A\* (Haversine)** | **796** | **0.08 ms** | **0.22 ms** | **3.63× fewer (1.89× faster)** |
| **City Grid 102K** (102,400 nodes / 426,822 edges) | Standard Dijkstra | 75,174 | 7.51 ms | 10.74 ms | 1.00× |
| **City Grid 102K** (102,400 nodes / 426,822 edges) | Bidirectional Dijkstra | 63,456 | 7.91 ms | 11.35 ms | 1.18× |
| **City Grid 102K** (102,400 nodes / 426,822 edges) | **A\* (Haversine)** | **35,152** | **6.21 ms** | **12.86 ms** | **2.14× fewer (1.21× faster)** |

![OSM Route Engine Benchmark Results](benchmarks/routing_benchmark.png)

## Live Interactive Visualizer

- **Live Demo:** [naitik-cs.github.io/assets/demos/osm-route-engine/](https://naitik-cs.github.io/assets/demos/osm-route-engine/)
- Click any two intersections on the real Udaipur map to animate explored nodes vs. optimal shortest path across Dijkstra, Bidirectional Dijkstra, and A\*.

## Quick Start

```bash
make test    # Verifies bit-for-bit distance equivalence across 50 random O-D pairs + edge cases
make bench   # Runs -O3 benchmarks on 102K city network + real Udaipur OSM road graph
```
