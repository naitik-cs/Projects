import json
from pathlib import Path
import random
import time
import uuid
from typing import Any, Callable
import redis

LUA_DIR = Path(__file__).resolve().parent.parent / "lua"


class FaultTolerantJobQueue:
    """Redis-backed idempotent job queue with atomic Lua enqueue/dequeue/retry promotion,
    visibility-timeout crash recovery, exponential backoff with jitter, and DLQ replay.
    """

    READY_KEY = "pq:jobs:ready"
    DELAYED_KEY = "pq:jobs:delayed"
    PROCESSING_KEY = "pq:jobs:processing"
    DLQ_KEY = "pq:jobs:dlq"

    def __init__(
        self,
        client: redis.Redis,
        idempotency_ttl_sec: int = 86_400,
        visibility_timeout_sec: float = 30.0,
    ):
        self.client = client
        self.idempotency_ttl_sec = idempotency_ttl_sec
        self.visibility_timeout_sec = visibility_timeout_sec
        self._enqueue_lua = client.register_script((LUA_DIR / "enqueue_job.lua").read_text())
        self._promote_lua = client.register_script((LUA_DIR / "promote_retries.lua").read_text())
        self._dequeue_lua = client.register_script((LUA_DIR / "dequeue_job.lua").read_text())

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
        """Atomically enqueues a job via Lua. Returns (job_dict, created_new)."""
        job_id = uuid.uuid4().hex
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
        idemp_redis_key = self._idemp_key(idempotency_key) if idempotency_key else ""
        created, actual_id = self._enqueue_lua(
            keys=[self.READY_KEY, self._job_key(job_id), idemp_redis_key],
            args=[job_id, json.dumps(job), self.idempotency_ttl_sec],
        )
        if int(created) == 1:
            return job, True
        existing = self.get_job(str(actual_id))
        return (existing or job), False

    def get_job(self, job_id: str) -> dict[str, Any] | None:
        raw = self.client.get(self._job_key(job_id))
        return json.loads(raw) if raw else None

    def promote_due_retries(self, now: float | None = None, batch_limit: int = 100) -> int:
        ts = now if now is not None else time.time()
        moved = self._promote_lua(
            keys=[self.DELAYED_KEY, self.READY_KEY],
            args=[ts, batch_limit],
        )
        return int(moved)

    def reclaim_stale_processing(self, now: float | None = None, batch_limit: int = 100) -> int:
        """Visibility-timeout reaper: atomically re-queues leased jobs whose worker crashed."""
        ts = now if now is not None else time.time()
        reclaimed = self._promote_lua(
            keys=[self.PROCESSING_KEY, self.READY_KEY],
            args=[ts, batch_limit],
        )
        return int(reclaimed)

    def dequeue(self, timeout_sec: int = 0) -> dict[str, Any] | None:
        now = time.time()
        self.promote_due_retries(now=now)
        self.reclaim_stale_processing(now=now)

        deadline = now + self.visibility_timeout_sec
        job_id = self._dequeue_lua(keys=[self.READY_KEY, self.PROCESSING_KEY], args=[deadline])
        if not job_id and timeout_sec > 0:
            end_wait = time.time() + timeout_sec
            while time.time() < end_wait and not job_id:
                time.sleep(0.02)
                t = time.time()
                self.promote_due_retries(now=t)
                self.reclaim_stale_processing(now=t)
                job_id = self._dequeue_lua(
                    keys=[self.READY_KEY, self.PROCESSING_KEY],
                    args=[t + self.visibility_timeout_sec],
                )
        if not job_id:
            return None

        job = self.get_job(str(job_id))
        if not job:
            self.client.zrem(self.PROCESSING_KEY, job_id)
            return None
        job["status"] = "processing"
        job["attempts"] += 1
        job["updated_at"] = time.time()
        self.client.set(self._job_key(str(job_id)), json.dumps(job))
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
