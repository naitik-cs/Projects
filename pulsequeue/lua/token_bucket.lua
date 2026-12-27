-- Atomic Token Bucket Rate Limiter (uses Redis server clock unless test override is supplied)
-- KEYS[1]: bucket hash key
-- ARGV[1]: capacity (max tokens)
-- ARGV[2]: refill_rate (tokens per second)
-- ARGV[3]: now_ms (0 -> use authoritative Redis TIME; >0 -> deterministic test clock)
-- ARGV[4]: cost (tokens requested, usually 1)

local key = KEYS[1]
local capacity = tonumber(ARGV[1])
local refill_rate = tonumber(ARGV[2])
local now_ms = tonumber(ARGV[3])
local cost = tonumber(ARGV[4])

if now_ms == nil or now_ms <= 0 then
  local t = redis.call("TIME")
  now_ms = tonumber(t[1]) * 1000 + math.floor(tonumber(t[2]) / 1000)
end

local data = redis.call("HMGET", key, "tokens", "last_ms")
local tokens = tonumber(data[1])
local last_ms = tonumber(data[2])

if tokens == nil or last_ms == nil then
  tokens = capacity
  last_ms = now_ms
else
  local elapsed_sec = math.max(0, (now_ms - last_ms) / 1000.0)
  tokens = math.min(capacity, tokens + elapsed_sec * refill_rate)
  -- Monotonic guard: never move last_ms backwards
  last_ms = math.max(last_ms, now_ms)
end

local allowed = 0
local retry_after_ms = 0

if tokens >= cost then
  allowed = 1
  tokens = tokens - cost
else
  local deficit = cost - tokens
  if refill_rate > 0 then
    retry_after_ms = math.ceil((deficit / refill_rate) * 1000.0)
  else
    retry_after_ms = 60000
  end
end

local ttl_sec = math.max(60, math.ceil((capacity / math.max(refill_rate, 0.001)) * 2))
redis.call("HSET", key, "tokens", string.format("%.6f", tokens), "last_ms", tostring(last_ms))
redis.call("EXPIRE", key, ttl_sec)

return {allowed, math.floor(tokens), retry_after_ms}
