import os
import time
from typing import Any, Literal

import redis
from fastapi import FastAPI, Header, HTTPException, Response
from prometheus_client import CONTENT_TYPE_LATEST, generate_latest
from pydantic import BaseModel, Field

from app.metrics import JOBS_DLQ_REPLAYED, JOBS_ENQUEUED, RATE_LIMIT_DECISIONS, RATE_LIMIT_LATENCY
from app.queue import FaultTolerantJobQueue
from app.rate_limiter import RedisRateLimiter


class RateLimitRequest(BaseModel):
    client_id: str = Field(..., min_length=1)
    algorithm: Literal["token_bucket", "sliding_window"] = "token_bucket"
    limit: int = Field(default=100, ge=1)
    refill_rate: float = Field(default=10.0, gt=0)
    window_ms: int = Field(default=60_000, ge=100)
    cost: int = Field(default=1, ge=1)


class EnqueueJobRequest(BaseModel):
    task_type: str = Field(..., min_length=1)
    payload: dict[str, Any] = Field(default_factory=dict)
    max_retries: int = Field(default=3, ge=1, le=10)
    base_backoff_sec: float = Field(default=0.5, ge=0.01)


def create_app(redis_client: redis.Redis | None = None) -> FastAPI:
    app = FastAPI(
        title="PulseQueue — Distributed Rate Limiter & Fault-Tolerant Job Queue",
        version="1.0.0",
    )
    client = redis_client or redis.Redis.from_url(
        os.getenv("REDIS_URL", "redis://localhost:6379/0"),
        decode_responses=True,
    )
    limiter = RedisRateLimiter(client)
    queue = FaultTolerantJobQueue(client)

    app.state.redis = client
    app.state.limiter = limiter
    app.state.queue = queue

    @app.get("/health")
    def health():
        client.ping()
        return {"status": "ok"}

    @app.get("/metrics")
    def metrics():
        return Response(generate_latest(), media_type=CONTENT_TYPE_LATEST)

    @app.post("/api/v1/ratelimit/check")
    def check_rate_limit(req: RateLimitRequest, response: Response):
        t0 = time.perf_counter()
        if req.algorithm == "token_bucket":
            decision = limiter.check_token_bucket(
                key=req.client_id,
                capacity=req.limit,
                refill_rate=req.refill_rate,
                cost=req.cost,
            )
        else:
            decision = limiter.check_sliding_window(
                key=req.client_id,
                limit=req.limit,
                window_ms=req.window_ms,
            )
        elapsed = time.perf_counter() - t0
        RATE_LIMIT_LATENCY.labels(algorithm=decision.algorithm).observe(elapsed)
        RATE_LIMIT_DECISIONS.labels(
            algorithm=decision.algorithm,
            outcome="allowed" if decision.allowed else "rejected",
        ).inc()

        response.headers["X-RateLimit-Remaining"] = str(decision.remaining)
        if not decision.allowed:
            retry_sec = max(1, (decision.retry_after_ms + 999) // 1000)
            raise HTTPException(
                status_code=429,
                detail={
                    "allowed": False,
                    "remaining": decision.remaining,
                    "retry_after_ms": decision.retry_after_ms,
                    "algorithm": decision.algorithm,
                },
                headers={
                    "Retry-After": str(retry_sec),
                    "X-RateLimit-Remaining": "0",
                },
            )
        return {
            "allowed": True,
            "remaining": decision.remaining,
            "retry_after_ms": 0,
            "algorithm": decision.algorithm,
        }

    @app.post("/api/v1/jobs", status_code=202)
    def enqueue_job(
        req: EnqueueJobRequest,
        idempotency_key: str | None = Header(default=None, alias="Idempotency-Key"),
    ):
        job, created = queue.enqueue(
            task_type=req.task_type,
            payload=req.payload,
            max_retries=req.max_retries,
            base_backoff_sec=req.base_backoff_sec,
            idempotency_key=idempotency_key,
        )
        JOBS_ENQUEUED.labels(
            task_type=req.task_type,
            deduplicated="false" if created else "true",
        ).inc()
        return {"job": job, "deduplicated": not created}

    @app.get("/api/v1/jobs/{job_id}")
    def get_job(job_id: str):
        job = queue.get_job(job_id)
        if not job:
            raise HTTPException(status_code=404, detail="Job not found")
        return job

    @app.get("/api/v1/queue/stats")
    def queue_stats():
        return queue.stats()

    @app.post("/api/v1/dlq/replay")
    def replay_dlq(limit: int = 100):
        ids = queue.replay_dlq(limit=limit)
        if ids:
            JOBS_DLQ_REPLAYED.inc(len(ids))
        return {"replayed_count": len(ids), "job_ids": ids}

    return app


app = create_app()
