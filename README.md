# Systems, Distributed Backend & Algorithms Engineering Portfolio

Flagship systems, distributed backend, and graph-algorithm engineering projects by **Naitik Sharma** ([naitik-cs.github.io](https://naitik-cs.github.io)).

## Featured Projects

| Project | Stack | Key Measured Benchmark | Directory |
| :--- | :--- | :--- | :--- |
| **LSM-KV Storage Engine** | C++17, POSIX WAL (CRC32 + `fsync`), SSTables, Bloom Filters, LRU Cache | **512k buffered / 4.5k `fsync` writes/s**, **99.30% disk I/O eliminated (25.5× speedup)**, **50% space reclaimed** | [`lsm-kv/`](lsm-kv/) |
| **PulseQueue** | Python, FastAPI, Redis 7 Lua (`EVALSHA`), Prometheus, Docker Compose | **25.7k req/s** Redis Lua Token Bucket (**0 overshoot** across 32 threads), **568 req/s** FastAPI HTTP, **10.5k jobs/s** atomic enqueue | [`pulsequeue/`](pulsequeue/) |
| **OSM Route Engine** | C++17, Dijkstra, Bidirectional Dijkstra, A\* (Cached Haversine), OpenStreetMap, Leaflet | **0.06 ms** avg & **3.76× fewer nodes** (1.99× faster) on real Udaipur OSM; **6.11 ms** on 102K synthetic grid | [`osm-route-engine/`](osm-route-engine/) |

## Live Demo & Full Deep Dives

- **Live Udaipur Shortest-Path Visualizer:** [naitik-cs.github.io/assets/demos/osm-route-engine/](https://naitik-cs.github.io/assets/demos/osm-route-engine/)
- **Full Portfolio & Architecture Diagrams:** [naitik-cs.github.io/projects/](https://naitik-cs.github.io/projects/)

## Automated CI

Every push runs C++17 unit test suites (`lsm-kv` and `osm-route-engine`) alongside live Redis-backed integration & concurrency tests (`pulsequeue`) via [`.github/workflows/ci.yml`](.github/workflows/ci.yml).
