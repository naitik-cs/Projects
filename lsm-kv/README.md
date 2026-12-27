# LSM-KV — Crash-Safe LSM-Tree Key-Value Storage Engine (C++17)

A lightweight, crash-safe embedded Log-Structured Merge-Tree (LSM-Tree) key-value storage engine built from scratch in modern **C++17** with zero third-party runtime dependencies.

## Features

- **Write-Ahead Log (WAL) with CRC32 Integrity:** Binary framed append-only WAL (`[crc32:4][op:1][klen:4][vlen:4][key][value]`) supporting resilient crash-recovery replay that cleanly ignores truncated or corrupted tail frames.
- **Sorted MemTable & Immutable SSTables:** Automatically flushes sorted in-memory entries to immutable disk-backed SSTables with sparse key indices (`stride = 16`) for bounded binary-search disk scans.
- **Per-SSTable Bloom Filters:** Kirsch–Mitzenmacher double-hashing Bloom filters (`10 bits/key`, empirical FPR `0.77%`) embedded directly in each SSTable trailer to skip missing-key disk seeks.
- **Thread-Safe $O(1)$ LRU Cache:** Doubly-linked list + hash map cache with hit/miss/eviction telemetry.
- **Tiered Compaction & Range Scans:** Merges overlapping SSTables newest-to-oldest, reclaims overwritten versions and deletion tombstones, and supports inclusive `[start, end]` ordered scans.

## Measured Benchmarks (`g++ -std=c++17 -O3`)

| Workload | Throughput | p50 Latency | p99 Latency | Key Metric |
| :--- | ---: | ---: | ---: | :--- |
| Sequential Writes (50k keys, 128B val) | **765,949 ops/s** | 0.79 µs | 3.04 µs | WAL + MemTable + SSTable flush |
| Warm LRU Cache Reads (20k ops) | **4,099,551 ops/s** | 0.08 µs | 0.50 µs | 100% cache hit rate |
| Cold Random Point Reads (20k ops) | **195,425 ops/s** | 5.25 µs | 8.58 µs | Sparse-index bounded disk scan |
| Missing Keys (Bloom Filter **OFF**) | 197,447 ops/s | 4.92 µs | 9.00 µs | 19,995 SSTable disk reads |
| Missing Keys (Bloom Filter **ON**) | **5,049,708 ops/s** | 0.12 µs | 0.29 µs | **99.30% disk I/O eliminated (25.57× speedup)** |
| Full Compaction (28 → 1 SSTable) | **58.11 ms** | — | — | **14.27 MB → 7.13 MB (50.01% reclaimed)** |

![LSM-KV Benchmark Results](benchmarks/lsm_benchmark.png)

## Quick Start

```bash
make test    # Build & run unit, compaction, Bloom, LRU, and WAL crash-recovery tests
make bench   # Run -O3 throughput, latency, Bloom filter, and compaction benchmarks
```
