from prometheus_client import Counter, Histogram

RATE_LIMIT_DECISIONS = Counter(
    "pulsequeue_rate_limit_decisions_total",
    "Total rate-limit decisions by algorithm and outcome",
    ["algorithm", "outcome"],
)

RATE_LIMIT_LATENCY = Histogram(
    "pulsequeue_rate_limit_latency_seconds",
    "Latency of atomic Redis Lua rate-limit checks",
    ["algorithm"],
    buckets=(0.0005, 0.001, 0.0025, 0.005, 0.01, 0.025, 0.05, 0.1),
)

JOBS_ENQUEUED = Counter(
    "pulsequeue_jobs_enqueued_total",
    "Total jobs enqueued by task type and deduplication outcome",
    ["task_type", "deduplicated"],
)

JOBS_DLQ_REPLAYED = Counter(
    "pulsequeue_dlq_replayed_total",
    "Total jobs replayed from the Dead-Letter Queue",
)
