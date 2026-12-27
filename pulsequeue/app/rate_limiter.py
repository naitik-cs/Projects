from dataclasses import dataclass
from pathlib import Path
import time
import uuid
import redis

LUA_DIR = Path(__file__).resolve().parent.parent / "lua"


@dataclass
class RateLimitDecision:
    allowed: bool
    remaining: int
    retry_after_ms: int
    algorithm: str


class RedisRateLimiter:
    """Atomic distributed rate limiter executing Lua scripts inside Redis (EVALSHA)."""

    def __init__(self, client: redis.Redis):
        self.client = client
        self._token_bucket = client.register_script((LUA_DIR / "token_bucket.lua").read_text())
        self._sliding_window = client.register_script((LUA_DIR / "sliding_window.lua").read_text())

    def check_token_bucket(
        self,
        key: str,
        capacity: int = 100,
        refill_rate: float = 10.0,
        cost: int = 1,
        now_ms: int | None = None,
    ) -> RateLimitDecision:
        ts = now_ms if now_ms is not None else int(time.time() * 1000)
        allowed, remaining, retry_ms = self._token_bucket(
            keys=[f"pq:rl:tb:{key}"],
            args=[capacity, refill_rate, ts, cost],
        )
        return RateLimitDecision(
            allowed=bool(int(allowed)),
            remaining=int(remaining),
            retry_after_ms=int(retry_ms),
            algorithm="token_bucket",
        )

    def check_sliding_window(
        self,
        key: str,
        limit: int = 100,
        window_ms: int = 60_000,
        now_ms: int | None = None,
    ) -> RateLimitDecision:
        ts = now_ms if now_ms is not None else int(time.time() * 1000)
        member = f"{ts}:{uuid.uuid4().hex[:12]}"
        allowed, remaining, retry_ms = self._sliding_window(
            keys=[f"pq:rl:sw:{key}"],
            args=[limit, window_ms, ts, member],
        )
        return RateLimitDecision(
            allowed=bool(int(allowed)),
            remaining=int(remaining),
            retry_after_ms=int(retry_ms),
            algorithm="sliding_window",
        )
