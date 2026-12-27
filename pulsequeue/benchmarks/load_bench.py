from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import time

import numpy as np
import redis
from fastapi.testclient import TestClient

from app.main import create_app
from app.queue import FaultTolerantJobQueue
from app.rate_limiter import RedisRateLimiter


def bench_rate_limiter(client: redis.Redis, algorithm: str, workers: int, total_ops: int) -> dict:
    client.flushdb()
    limiter = RedisRateLimiter(client)
    per_worker = total_ops // workers

    def run_worker(wid: int) -> list[float]:
        lats = []
        for i in range(per_worker):
            key = f"bench:{algorithm}:{wid}:{i % 50}"
            t0 = time.perf_counter()
            if algorithm == "token_bucket":
                limiter.check_token_bucket(key, capacity=10_000, refill_rate=10_000.0)
            else:
                limiter.check_sliding_window(key, limit=10_000, window_ms=60_000)
            lats.append((time.perf_counter() - t0) * 1000.0)
        return lats

    t_start = time.perf_counter()
    with ThreadPoolExecutor(max_workers=workers) as pool:
        all_lats = [lat for chunk in pool.map(run_worker, range(workers)) for lat in chunk]
    elapsed = time.perf_counter() - t_start
    arr = np.array(all_lats)
    return {
        "workers": workers,
        "ops": len(all_lats),
        "rps": round(len(all_lats) / elapsed, 2),
        "p50_ms": round(float(np.percentile(arr, 50)), 3),
        "p95_ms": round(float(np.percentile(arr, 95)), 3),
        "p99_ms": round(float(np.percentile(arr, 99)), 3),
    }


def bench_concurrency_accuracy(client: redis.Redis) -> dict:
    client.flushdb()
    limiter = RedisRateLimiter(client)
    fixed_ts = 1_700_000_000_000
    capacity = 250
    total_requests = 1000

    with ThreadPoolExecutor(max_workers=32) as pool:
        tb_allowed = sum(
            pool.map(
                lambda _: limiter.check_token_bucket("race:tb", capacity=capacity, refill_rate=0.001, now_ms=fixed_ts).allowed,
                range(total_requests),
            )
        )
        sw_allowed = sum(
            pool.map(
                lambda _: limiter.check_sliding_window("race:sw", limit=capacity, window_ms=60_000, now_ms=fixed_ts).allowed,
                range(total_requests),
            )
        )

    return {
        "threads": 32,
        "total_requests": total_requests,
        "configured_limit": capacity,
        "token_bucket_allowed": tb_allowed,
        "sliding_window_allowed": sw_allowed,
        "overshoot": max(abs(tb_allowed - capacity), abs(sw_allowed - capacity)),
    }


def bench_job_queue(client: redis.Redis, num_jobs: int = 3000) -> dict:
    client.flushdb()
    q = FaultTolerantJobQueue(client)

    t0 = time.perf_counter()
    enq_lats = []
    for i in range(num_jobs):
        s = time.perf_counter()
        q.enqueue("compute", {"idx": i}, idempotency_key=f"job-{i}")
        enq_lats.append((time.perf_counter() - s) * 1000.0)
    enq_sec = time.perf_counter() - t0

    t1 = time.perf_counter()
    proc_lats = []
    for _ in range(num_jobs):
        s = time.perf_counter()
        res = q.process_one(lambda j: {"ok": True})
        assert res is not None and res["status"] == "completed"
        proc_lats.append((time.perf_counter() - s) * 1000.0)
    proc_sec = time.perf_counter() - t1

    enq_arr = np.array(enq_lats)
    proc_arr = np.array(proc_lats)
    return {
        "num_jobs": num_jobs,
        "enqueue_jps": round(num_jobs / enq_sec, 2),
        "enqueue_p50_ms": round(float(np.percentile(enq_arr, 50)), 3),
        "enqueue_p99_ms": round(float(np.percentile(enq_arr, 99)), 3),
        "process_jps": round(num_jobs / proc_sec, 2),
        "process_p50_ms": round(float(np.percentile(proc_arr, 50)), 3),
        "process_p99_ms": round(float(np.percentile(proc_arr, 99)), 3),
    }


def bench_fastapi_http(client: redis.Redis, num_requests: int = 1000) -> dict:
    """Measures full FastAPI ASGI/Pydantic/Prometheus/Redis HTTP endpoint latency & throughput."""
    client.flushdb()
    app = create_app(redis_client=client)
    http = TestClient(app)
    lats = []
    t0 = time.perf_counter()
    for i in range(num_requests):
        s = time.perf_counter()
        r = http.post(
            "/api/v1/ratelimit/check",
            json={"client_id": f"http-user-{i % 20}", "algorithm": "token_bucket", "limit": 10_000, "refill_rate": 10_000.0},
        )
        assert r.status_code == 200
        lats.append((time.perf_counter() - s) * 1000.0)
    elapsed = time.perf_counter() - t0
    arr = np.array(lats)
    return {
        "requests": num_requests,
        "rps": round(num_requests / elapsed, 2),
        "p50_ms": round(float(np.percentile(arr, 50)), 3),
        "p95_ms": round(float(np.percentile(arr, 95)), 3),
        "p99_ms": round(float(np.percentile(arr, 99)), 3),
    }


def main():
    url = os.getenv("REDIS_URL", "redis://localhost:6379/14")
    client = redis.Redis.from_url(url, decode_responses=True, max_connections=64)

    results = {
        "token_bucket": [bench_rate_limiter(client, "token_bucket", w, 8000) for w in (1, 4, 8, 16)],
        "sliding_window": [bench_rate_limiter(client, "sliding_window", w, 8000) for w in (1, 4, 8, 16)],
        "fastapi_http": bench_fastapi_http(client, 1000),
        "concurrency_accuracy": bench_concurrency_accuracy(client),
        "job_queue": bench_job_queue(client, 3000),
    }
    client.flushdb()

    out_path = Path("benchmarks/results.json")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(json.dumps(results, indent=2))
    print(json.dumps(results, indent=2))


if __name__ == "__main__":
    main()
