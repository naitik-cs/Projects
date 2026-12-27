import json
import random
import time
import uuid
from typing import Any, Callable
import redis


class FaultTolerantJobQueue:
    """Redis-backed idempotent job queue with exponential backoff retries and Dead-Letter Queue."""

    READY_KEY = "pq:jobs:ready"
    DELAYED_KEY = "pq:jobs:delayed"
    PROCESSING_KEY = "pq:jobs:processing"
    DLQ_KEY = "pq:jobs:dlq"

    def __init__(self, client: redis.Redis, idempotency_ttl_sec: int = 86_400):
        self.client = client
        self.idempotency_ttl_sec = idempotency_ttl_sec

    @staticmethod
    def _job_key(job_id: str) -> str:
        return f"pq:job:{job_id}"

    @staticmethod
    def _idemp_key(idempotency_key: str) -> str:
        return f"pq:idemp:{idempotency_key}"

    def enqueue(
        self,
        task_type: str,
        payload: dict[str, Any],
        max_retries: int = 3,
        base_backoff_sec: float = 0.5,
        idempotency_key: str | None = None,
    ) -> tuple[dict[str, Any], bool]:
        """Enqueues a job. Returns (job_dict, created_new)."""
        if idempotency_key:
            existing_id = self.client.get(self._idemp_key(idempotency_key))
            if existing_id:
                existing_job = self.get_job(existing_id)
                if existing_job:
                    return existing_job, False

        job_id = uuid.uuid4().hex
        if idempotency_key:
            # Atomic SET NX prevents concurrent duplicate enqueues
            acquired = self.client.set(
                self._idemp_key(idempotency_key),
                job_id,
                nx=True,
                ex=self.idempotency_ttl_sec,
            )
            if not acquired:
                existing_id = self.client.get(self._idemp_key(idempotency_key))
                existing_job = self.get_job(existing_id) if existing_id else None
                if existing_job:
                    return existing_job, False

        now = time.time()
        job = {
            "id": job_id,
            "task_type": task_type,
            "payload": payload,
            "status": "queued",
            "attempts": 0,
            "max_retries": max_retries,
            "base_backoff_sec": base_backoff_sec,
            "idempotency_key": idempotency_key,
            "created_at": now,
            "updated_at": now,
            "last_error": None,
            "result": None,
        }
        pipe = self.client.pipeline()
        pipe.set(self._job_key(job_id), json.dumps(job))
        pipe.rpush(self.READY_KEY, job_id)
        pipe.execute()
        return job, True

    def get_job(self, job_id: str) -> dict[str, Any] | None:
        raw = self.client.get(self._job_key(job_id))
        return json.loads(raw) if raw else None

    def promote_due_retries(self, now: float | None = None) -> int:
        ts = now if now is not None else time.time()
        due_ids = self.client.zrangebyscore(self.DELAYED_KEY, "-inf", ts)
        if not due_ids:
            return 0
        pipe = self.client.pipeline()
        for job_id in due_ids:
            pipe.zrem(self.DELAYED_KEY, job_id)
            pipe.rpush(self.READY_KEY, job_id)
        pipe.execute()
        return len(due_ids)

    def dequeue(self, timeout_sec: int = 0) -> dict[str, Any] | None:
        self.promote_due_retries()
        if timeout_sec > 0:
            item = self.client.blpop(self.READY_KEY, timeout=timeout_sec)
            job_id = item[1] if item else None
        else:
            job_id = self.client.lpop(self.READY_KEY)
        if not job_id:
            return None

        job = self.get_job(job_id)
        if not job:
            return None
        job["status"] = "processing"
        job["attempts"] += 1
        job["updated_at"] = time.time()
        pipe = self.client.pipeline()
        pipe.set(self._job_key(job_id), json.dumps(job))
        pipe.zadd(self.PROCESSING_KEY, {job_id: time.time()})
        pipe.execute()
        return job

    def ack(self, job_id: str, result: Any = None) -> dict[str, Any] | None:
        job = self.get_job(job_id)
        if not job:
            return None
        job["status"] = "completed"
        job["result"] = result
        job["updated_at"] = time.time()
        pipe = self.client.pipeline()
        pipe.zrem(self.PROCESSING_KEY, job_id)
        pipe.set(self._job_key(job_id), json.dumps(job))
        pipe.execute()
        return job

    def nack(self, job_id: str, error_msg: str, jitter: bool = True) -> dict[str, Any] | None:
        job = self.get_job(job_id)
        if not job:
            return None
        job["last_error"] = error_msg
        job["updated_at"] = time.time()

        pipe = self.client.pipeline()
        pipe.zrem(self.PROCESSING_KEY, job_id)

        if job["attempts"] < job["max_retries"]:
            backoff = float(job["base_backoff_sec"]) * (2 ** (job["attempts"] - 1))
            if jitter:
                backoff += random.uniform(0, backoff * 0.25)
            job["status"] = "retrying"
            next_run = time.time() + backoff
            pipe.set(self._job_key(job_id), json.dumps(job))
            pipe.zadd(self.DELAYED_KEY, {job_id: next_run})
        else:
            job["status"] = "dlq"
            pipe.set(self._job_key(job_id), json.dumps(job))
            pipe.rpush(self.DLQ_KEY, job_id)

        pipe.execute()
        return job

    def process_one(
        self,
        handler: Callable[[dict[str, Any]], Any],
        timeout_sec: int = 0,
        jitter: bool = True,
    ) -> dict[str, Any] | None:
        job = self.dequeue(timeout_sec=timeout_sec)
        if not job:
            return None
        try:
            res = handler(job)
            return self.ack(job["id"], result=res)
        except Exception as exc:
            return self.nack(job["id"], str(exc), jitter=jitter)

    def replay_dlq(self, limit: int = 100) -> list[str]:
        replayed: list[str] = []
        for _ in range(limit):
            job_id = self.client.lpop(self.DLQ_KEY)
            if not job_id:
                break
            job = self.get_job(job_id)
            if not job:
                continue
            job["status"] = "queued"
            job["attempts"] = 0
            job["last_error"] = None
            job["updated_at"] = time.time()
            pipe = self.client.pipeline()
            pipe.set(self._job_key(job_id), json.dumps(job))
            pipe.rpush(self.READY_KEY, job_id)
            pipe.execute()
            replayed.append(job_id)
        return replayed

    def stats(self) -> dict[str, int]:
        pipe = self.client.pipeline()
        pipe.llen(self.READY_KEY)
        pipe.zcard(self.DELAYED_KEY)
        pipe.zcard(self.PROCESSING_KEY)
        pipe.llen(self.DLQ_KEY)
        ready, delayed, processing, dlq = pipe.execute()
        return {
            "ready": int(ready),
            "delayed": int(delayed),
            "processing": int(processing),
            "dlq": int(dlq),
        }
