-- Atomic Sliding Window Log Rate Limiter (uses Redis server clock unless test override is supplied)
-- KEYS[1]: sorted set key
-- ARGV[1]: limit (max requests in window)
-- ARGV[2]: window_ms (window size in milliseconds)
-- ARGV[3]: now_ms (0 -> use authoritative Redis TIME; >0 -> deterministic test clock)
-- ARGV[4]: member_id (unique request identifier)

local key = KEYS[1]
local limit = tonumber(ARGV[1])
local window_ms = tonumber(ARGV[2])
local now_ms = tonumber(ARGV[3])
local member_id = ARGV[4]

if now_ms == nil or now_ms <= 0 then
  local t = redis.call("TIME")
  now_ms = tonumber(t[1]) * 1000 + math.floor(tonumber(t[2]) / 1000)
end

local window_start = now_ms - window_ms
redis.call("ZREMRANGEBYSCORE", key, "-inf", window_start)

local count = redis.call("ZCARD", key)
local allowed = 0
local remaining = 0
local retry_after_ms = 0

if count < limit then
  redis.call("ZADD", key, now_ms, member_id)
  redis.call("PEXPIRE", key, window_ms + 1000)
  allowed = 1
  remaining = limit - (count + 1)
else
  local oldest = redis.call("ZRANGE", key, 0, 0, "WITHSCORES")
  if #oldest >= 2 then
    local oldest_ts = tonumber(oldest[2])
    retry_after_ms = math.max(1, (oldest_ts + window_ms) - now_ms)
  else
    retry_after_ms = window_ms
  end
  remaining = 0
end

return {allowed, remaining, retry_after_ms}
