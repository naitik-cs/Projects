# PulseQueue — Distributed Rate Limiter & Fault-Tolerant Job Queue

A distributed rate-limiting and background job-processing microservice built with **FastAPI**, **Redis 7 Lua scripts (`EVALSHA`)**, **Prometheus**, and **Docker Compose**.

## Core Architecture & Atomic Lua Guarantees

- **Atomic Redis Lua Rate Limiters (`lua/token_bucket.lua`, `lua/sliding_window.lua`):**
  - Uses Redis server clock (`redis.call("TIME")`) by default to prevent NTP clock skew across stateless API replicas, with monotonic timestamp guards.
  - Eliminates TOCTOU check-then-act race conditions under concurrent load (`0` overshoot verified across 32 threads).
- **Atomic Lua Job Queue (`lua/enqueue_job.lua`, `lua/dequeue_job.lua`, `lua/promote_retries.lua`):**
  - **Race-Free Idempotency (`enqueue_job.lua`):** Executes `SET ... NX EX` deduplication, job JSON payload `SET`, and `RPUSH` atomically in one Lua round trip.
  - **Visibility-Timeout Leases & Crash Recovery (`dequeue_job.lua` + `reclaim_stale_processing`):** Moves jobs atomically from `ready` to an active `processing` sorted set with lease deadlines so crashed workers' jobs are re-enqueued after timeout.
  - **Atomic Delayed Retry Promotion & DLQ Replay (`promote_retries.lua`):** Uses exponential backoff with randomized jitter and moves exhausted jobs to `pq:jobs:dlq` with `/api/v1/dlq/replay`.
- **Observability:** Native `/metrics` Prometheus endpoint exposing decision counters, job telemetry, and latency histograms, paired with `docker-compose.yml` + `prometheus.yml`.

## Measured Benchmarks (Live Redis 7)

Direct Redis Lua client benchmarks are transparently separated from full FastAPI ASGI/HTTP endpoint overhead (`benchmarks/load_bench.py`):

| Benchmark Layer | Throughput | p50 Latency | p99 Latency | Scope / Verification |
| :--- | ---: | ---: | ---: | :--- |
| **Direct Redis Lua — Token Bucket (16 threads)** | **25,685 req/s** | 0.479 ms | 2.242 ms | `23,047 req/s` (`0.538 ms` p99) at 4 threads; **0 overshoot** (250/250, 32 threads) |
| **Direct Redis Lua — Sliding Window (16 threads)** | **23,091 req/s** | 0.514 ms | 2.467 ms | `17,939 req/s` (`0.719 ms` p99) at 4 threads; **0 overshoot** (250/250, 32 threads) |
| **Full FastAPI HTTP (`POST /api/v1/ratelimit/check`)** | **568 req/s** | 1.651 ms | 3.284 ms | Single-client in-process ASGI `TestClient` + Pydantic + Redis Lua + Prometheus |
| **Atomic Lua Idempotent Enqueue (3,000 jobs)** | **10,535 jobs/s** | 0.089 ms | 0.179 ms | Single-round-trip `enqueue_job.lua` (`SET NX` + `SET` + `RPUSH`) |
| **Worker Job Processing (3,000 jobs, 1 worker)** | **1,807 jobs/s** | 0.543 ms | 0.898 ms | Single-threaded loop, no-op handler, `dequeue_job.lua` + `ack` |

![PulseQueue Benchmark Results](benchmarks/pulsequeue_benchmark.png)

## Quick Start

```bash
docker compose up --build          # Starts Redis, FastAPI (:8000), Worker, and Prometheus (:9090)
PYTHONPATH=. REDIS_URL=redis://localhost:6379/15 pytest -v tests/test_pulsequeue.py
PYTHONPATH=. REDIS_URL=redis://localhost:6379/14 python3 benchmarks/load_bench.py
```
