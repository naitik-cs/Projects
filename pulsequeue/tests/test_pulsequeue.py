from concurrent.futures import ThreadPoolExecutor
import os
import time

import pytest
import redis
from fastapi.testclient import TestClient

from app.main import create_app
from app.queue import FaultTolerantJobQueue
from app.rate_limiter import RedisRateLimiter


@pytest.fixture
def redis_client():
    url = os.getenv("REDIS_URL", "redis://localhost:6379/15")
    client = redis.Redis.from_url(url, decode_responses=True)
    client.flushdb()
    yield client
    client.flushdb()


def test_token_bucket_burst_and_refill(redis_client):
    limiter = RedisRateLimiter(redis_client)
    t0 = 1_700_000_000_000

    # Consume full burst capacity of 5
    for i in range(5):
        dec = limiter.check_token_bucket("client_a", capacity=5, refill_rate=2.0, now_ms=t0)
        assert dec.allowed is True
        assert dec.remaining == 4 - i

    # 6th request at same timestamp rejected with retry_after_ms >= 500
    dec = limiter.check_token_bucket("client_a", capacity=5, refill_rate=2.0, now_ms=t0)
    assert dec.allowed is False
    assert dec.retry_after_ms >= 500

    # Advance 1000ms -> refills 2 tokens
    dec = limiter.check_token_bucket("client_a", capacity=5, refill_rate=2.0, now_ms=t0 + 1000)
    assert dec.allowed is True
    assert dec.remaining == 1


def test_sliding_window_exact_boundary(redis_client):
    limiter = RedisRateLimiter(redis_client)
    t0 = 1_700_000_000_000

    assert limiter.check_sliding_window("client_sw", limit=3, window_ms=1000, now_ms=t0).allowed
    assert limiter.check_sliding_window("client_sw", limit=3, window_ms=1000, now_ms=t0 + 200).allowed
    assert limiter.check_sliding_window("client_sw", limit=3, window_ms=1000, now_ms=t0 + 400).allowed

    blocked = limiter.check_sliding_window("client_sw", limit=3, window_ms=1000, now_ms=t0 + 900)
    assert blocked.allowed is False
    assert blocked.retry_after_ms == 100

    # At t0 + 1001 oldest entry expires -> allowed again
    allowed = limiter.check_sliding_window("client_sw", limit=3, window_ms=1000, now_ms=t0 + 1001)
    assert allowed.allowed is True


def test_zero_overshoot_under_concurrency(redis_client):
    """24 concurrent threads firing 200 requests against capacity=50 must allow EXACTLY 50."""
    limiter = RedisRateLimiter(redis_client)
    fixed_ts = 1_700_000_000_000

    def hit_tb(_):
        return limiter.check_token_bucket("hot_key_tb", capacity=50, refill_rate=0.001, now_ms=fixed_ts).allowed

    def hit_sw(_):
        return limiter.check_sliding_window("hot_key_sw", limit=50, window_ms=60_000, now_ms=fixed_ts).allowed

    with ThreadPoolExecutor(max_workers=24) as pool:
        tb_results = list(pool.map(hit_tb, range(200)))
        sw_results = list(pool.map(hit_sw, range(200)))

    assert sum(tb_results) == 50
    assert sum(sw_results) == 50


def test_job_queue_idempotency_retry_dlq_and_replay(redis_client):
    q = FaultTolerantJobQueue(redis_client)

    # 1. Idempotency deduplication
    job1, created1 = q.enqueue("send_email", {"to": "a@b.com"}, max_retries=3, base_backoff_sec=0.02, idempotency_key="req-123")
    job2, created2 = q.enqueue("send_email", {"to": "a@b.com"}, max_retries=3, base_backoff_sec=0.02, idempotency_key="req-123")
    assert created1 is True
    assert created2 is False
    assert job1["id"] == job2["id"]
    assert q.stats()["ready"] == 1

    # 2. Simulate failures exhausting max_retries -> moves to DLQ
    def always_fail(_job):
        raise RuntimeError("downstream 503")

    res1 = q.process_one(always_fail, jitter=False)
    assert res1["status"] == "retrying" and res1["attempts"] == 1
    assert q.stats()["delayed"] == 1

    time.sleep(0.03)
    res2 = q.process_one(always_fail, jitter=False)
    assert res2["status"] == "retrying" and res2["attempts"] == 2

    time.sleep(0.05)
    res3 = q.process_one(always_fail, jitter=False)
    assert res3["status"] == "dlq" and res3["attempts"] == 3
    assert q.stats()["dlq"] == 1

    # 3. Replay from DLQ -> succeeds on healthy handler
    replayed = q.replay_dlq()
    assert replayed == [job1["id"]]
    assert q.stats()["dlq"] == 0
    assert q.stats()["ready"] == 1

    final = q.process_one(lambda j: {"sent": j["payload"]["to"]})
    assert final["status"] == "completed"
    assert final["result"] == {"sent": "a@b.com"}


def test_fastapi_endpoints_and_prometheus_metrics(redis_client):
    app = create_app(redis_client=redis_client)
    client = TestClient(app)

    assert client.get("/health").status_code == 200

    # Rate limit check: limit=2 -> 2 allowed, 3rd returns 429
    payload = {"client_id": "api-user-1", "algorithm": "token_bucket", "limit": 2, "refill_rate": 0.1}
    assert client.post("/api/v1/ratelimit/check", json=payload).status_code == 200
    assert client.post("/api/v1/ratelimit/check", json=payload).status_code == 200
    r3 = client.post("/api/v1/ratelimit/check", json=payload)
    assert r3.status_code == 429
    assert "Retry-After" in r3.headers

    # Job enqueue with Idempotency-Key
    j1 = client.post("/api/v1/jobs", json={"task_type": "index_pdf", "payload": {"doc": 1}}, headers={"Idempotency-Key": "idem-1"})
    j2 = client.post("/api/v1/jobs", json={"task_type": "index_pdf", "payload": {"doc": 1}}, headers={"Idempotency-Key": "idem-1"})
    assert j1.status_code == 202 and j1.json()["deduplicated"] is False
    assert j2.status_code == 202 and j2.json()["deduplicated"] is True

    job_id = j1.json()["job"]["id"]
    assert client.get(f"/api/v1/jobs/{job_id}").status_code == 200
    assert client.get("/api/v1/queue/stats").json()["ready"] == 1

    # Prometheus metrics endpoint exposes custom counters & histograms
    m = client.get("/metrics")
    assert m.status_code == 200
    assert "pulsequeue_rate_limit_decisions_total" in m.text
    assert "pulsequeue_jobs_enqueued_total" in m.text


def test_concurrent_idempotency_and_visibility_timeout_reaper(redis_client):
    """Concurrent duplicate enqueues create exactly 1 job; crashed workers' leased jobs are reclaimed."""
    q = FaultTolerantJobQueue(redis_client, visibility_timeout_sec=0.05)

    def try_enqueue(_):
        job, created = q.enqueue("charge_card", {"amt": 50}, idempotency_key="pay-race-1")
        return job["id"], created

    with ThreadPoolExecutor(max_workers=16) as pool:
        results = list(pool.map(try_enqueue, range(40)))

    job_ids = {jid for jid, _ in results}
    created_count = sum(1 for _, created in results if created)
    assert len(job_ids) == 1
    assert created_count == 1
    assert q.stats()["ready"] == 1

    # Simulate worker crash after atomic dequeue (never calls ack/nack)
    leased = q.dequeue()
    assert leased is not None
    assert q.stats()["processing"] == 1 and q.stats()["ready"] == 0

    # Wait past visibility_timeout_sec -> next worker atomically reclaims & completes the job
    time.sleep(0.08)
    completed = q.process_one(lambda j: {"recovered": True})
    assert completed is not None
    assert completed["id"] == leased["id"]
    assert completed["status"] == "completed"
    assert completed["attempts"] == 2
    assert q.stats()["processing"] == 0

