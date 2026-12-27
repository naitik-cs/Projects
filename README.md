# Systems, Distributed Backend & Algorithms Engineering Portfolio

Flagship systems, distributed backend, and graph-algorithm engineering projects by **Naitik Sharma** ([naitik-cs.github.io](https://naitik-cs.github.io)).

## Featured Projects

| Project | Stack | Key Measured Benchmark | Directory |
| :--- | :--- | :--- | :--- |
| **LSM-KV Storage Engine** | C++17, WAL (CRC32), SSTables, Bloom Filters, LRU Cache, Compaction | **765k writes/s**, **5.05M miss ops/s**, **99.30% disk I/O eliminated (25.6× speedup)**, **50% space reclaimed** | [`lsm-kv/`](lsm-kv/) |
| **PulseQueue** | Python, FastAPI, Redis Lua (`EVALSHA`), Prometheus, Docker Compose | **22.1k req/s** Token Bucket, **18.2k req/s** Sliding Window, **0 overshoot** across 32 threads, **4.05k jobs/s** | [`pulsequeue/`](pulsequeue/) |
| **OSM Route Engine** | C++17, Dijkstra, Bidirectional Dijkstra, A\* (Haversine), OpenStreetMap, Leaflet | **0.08 ms** avg query & **3.63× fewer nodes** on Udaipur OSM (5.4k nodes); **6.21 ms** on 102K city graph | [`osm-route-engine/`](osm-route-engine/) |
| **Browser History & Polynomial DSA** | Python, Linked Lists | $O(1)$ browser visit / back / forward pointer simulation & linked polynomial arithmetic | [`browser using linked list.py`](browser%20using%20linked%20list.py) |

## Live Demo & Full Deep Dives

- **Live Udaipur Shortest-Path Visualizer:** [naitik-cs.github.io/assets/demos/osm-route-engine/](https://naitik-cs.github.io/assets/demos/osm-route-engine/)
- **Full Portfolio & Architecture Diagrams:** [naitik-cs.github.io/projects/](https://naitik-cs.github.io/projects/)

## Automated CI

Every push runs C++17 unit test suites (`lsm-kv` and `osm-route-engine`) alongside Redis-backed integration & concurrency tests (`pulsequeue`) via [`.github/workflows/ci.yml`](.github/workflows/ci.yml).
