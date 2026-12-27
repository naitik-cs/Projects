# PulseQueue — Distributed Rate Limiter & Fault-Tolerant Job Queue

A distributed rate-limiting and background job-processing microservice built with **FastAPI**, **Redis Lua scripts**, **Prometheus**, and **Docker Compose**.

## Features

- **Atomic Redis Lua Rate Limiters (`EVALSHA`):**
  - **Token Bucket (`lua/token_bucket.lua`):** Smooth burst absorption with continuous fractional refill.
  - **Sliding Window Log (`lua/sliding_window.lua`):** Exact rolling time-window enforcement via Redis Sorted Sets (`ZREMRANGEBYSCORE` + `ZCARD` + `ZADD`).
  - Zero TOCTOU race conditions across concurrent API replicas.
- **Fault-Tolerant Job Queue (`app/queue.py`, `app/worker.py`):**
  - **`Idempotency-Key` Deduplication** (`SET ... NX EX`) preventing duplicate job execution on client retries.
  - **Exponential Backoff with Jitter** via Redis Sorted Set delayed queue (`pq:jobs:delayed`).
  - **Dead-Letter Queue (DLQ)** with error capture and one-click `/api/v1/dlq/replay`.
- **Observability:** Native `/metrics` Prometheus endpoint exposing decision counters, job telemetry, and latency histograms, paired with `docker-compose.yml` + `prometheus.yml`.

## Measured Benchmarks (Live Redis 7, Multi-Threaded Load Test)

| Benchmark | Peak Throughput | p50 Latency | p99 Latency | Accuracy / Reliability |
| :--- | ---: | ---: | ---: | :--- |
| Atomic Token Bucket (4 workers) | **22,130 req/s** | 0.150 ms | 0.561 ms | **0 overshoot** (250/250 across 32 threads) |
| Atomic Sliding Window (16 workers) | **18,245 req/s** | 0.695 ms | 2.687 ms | **0 overshoot** (250/250 across 32 threads) |
| Idempotent Job Enqueue (3,000 jobs) | **4,050 jobs/s** | 0.233 ms | 0.509 ms | 100% deduplicated via `SET NX` |
| End-to-End Job Processing (3,000 jobs) | **2,016 jobs/s** | 0.470 ms | 0.893 ms | Exponential backoff + DLQ replay verified |

![PulseQueue Benchmark Results](benchmarks/pulsequeue_benchmark.png)

## Quick Start

```bash
docker compose up --build          # Starts Redis, FastAPI (:8000), Worker, and Prometheus (:9090)
REDIS_URL=redis://localhost:6379/15 pytest -v tests/test_pulsequeue.py
REDIS_URL=redis://localhost:6379/14 python benchmarks/load_bench.py
```
