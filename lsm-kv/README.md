# LSM-KV — Crash-Safe LSM-Tree Key-Value Storage Engine (C++17)

A lightweight, crash-safe embedded Log-Structured Merge-Tree (LSM-Tree) key-value storage engine built from scratch in modern **C++17** with zero third-party runtime dependencies.

## Features

- **POSIX Write-Ahead Log (WAL) with CRC32 Integrity:** Binary framed append-only WAL (`[crc32:4][op:1][klen:4][vlen:4][key][value]`) using POSIX `::open`/`::write`/`::fsync`, supporting resilient crash-recovery replay that cleanly stops at truncated or corrupted tail frames.
- **Sorted MemTable & Immutable SSTables:** Automatically flushes sorted in-memory entries to immutable disk-backed SSTables with sparse key indices (`stride = 16`) for bounded binary-search disk scans.
- **Per-SSTable Bloom Filters:** Kirsch–Mitzenmacher double-hashing Bloom filters (`10 bits/key`, empirical FPR `0.77%` in unit tests / `0.70%` on 20k benchmark misses) embedded directly in each SSTable trailer to skip missing-key disk seeks.
- **Thread-Safe $O(1)$ LRU Cache:** Doubly-linked list + hash map cache with hit/miss/eviction telemetry.
- **Full Major Compaction & Range Scans:** Merges overlapping SSTables newest-to-oldest in memory, reclaims overwritten versions and deletion tombstones, and supports inclusive `[start, end]` ordered scans.

## Measured Benchmarks (`g++ -std=c++17 -O3`, Linux container)

| Workload | Throughput | p50 Latency | p99 Latency | Notes |
| :--- | ---: | ---: | ---: | :--- |
| Sequential Writes (50k keys, buffered WAL) | **512,132 ops/s** | 1.33 µs | 2.71 µs | POSIX `write()` per op + MemTable + SSTable flush |
| Durable Writes (500 keys, `fsync=on`) | **4,469 ops/s** | 204.17 µs | 468.83 µs | Real POSIX `::fsync()` durability barrier per write |
| Warm LRU Cache Reads (20k ops) | **4,180,274 ops/s** | 0.08 µs | 0.54 µs | 100% application LRU cache hit rate |
| Uncached Point Reads (20k ops) | **195,284 ops/s** | 5.17 µs | 9.17 µs | App LRU cleared; OS page cache warm; sparse index (`stride=16`) |
| Missing Keys (Bloom Filter **OFF**) | 193,050 ops/s | 4.96 µs | 9.21 µs | `19,995` SSTable disk reads |
| Missing Keys (Bloom Filter **ON**) | **4,923,128 ops/s** | **0.12 µs** | **0.25 µs** | **99.30% disk I/O eliminated (25.50× speedup)**; `139` false-positive reads |
| Full Major Compaction (28 → 1 SSTable) | **58.01 ms** | — | — | **14.27 MB → 7.13 MB (50.01% reclaimed)** after 100% overwrite pass |

![LSM-KV Benchmark Results](benchmarks/lsm_benchmark.png)

## Known Limitations & Production Trade-Offs

- **Coarse Concurrency:** A single `std::mutex` guards `Put`/`Get`/`Compact`; a production engine (e.g., RocksDB) uses lock-free skip-list MemTables, group-commit WAL batching, and background compaction threads.
- **Compaction Durability Window:** Compaction writes the merged SSTable and deletes old files sequentially rather than committing through an atomic `fsync`'d `MANIFEST` pointer swap.
- **In-Memory Merge:** Full major compaction merges live SSTables in memory (`std::map`); scaling beyond RAM requires streaming external $k$-way merge iterators and leveled compaction.

## Quick Start

```bash
make test    # Build & run unit, compaction, Bloom, LRU, and WAL crash-recovery tests
make bench   # Run -O3 throughput, POSIX fsync, Bloom filter, and compaction benchmarks
```
