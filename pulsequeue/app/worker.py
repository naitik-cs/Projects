import os
import time
import redis
from app.queue import FaultTolerantJobQueue


def default_handler(job: dict) -> dict:
    task_type = job.get("task_type")
    payload = job.get("payload", {})
    if payload.get("force_fail"):
        raise RuntimeError("Simulated transient downstream failure")
    return {"processed": task_type, "echo": payload}


def run_worker():
    client = redis.Redis.from_url(
        os.getenv("REDIS_URL", "redis://localhost:6379/0"),
        decode_responses=True,
    )
    queue = FaultTolerantJobQueue(client)
    print("PulseQueue worker started, polling Redis...")
    while True:
        result = queue.process_one(default_handler, timeout_sec=1)
        if result is None:
            time.sleep(0.05)


if __name__ == "__main__":
    run_worker()
