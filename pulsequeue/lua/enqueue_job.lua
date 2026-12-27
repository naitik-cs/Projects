-- Atomic idempotent job enqueue
-- KEYS[1]: ready list key
-- KEYS[2]: job JSON string key (pq:job:<id>)
-- KEYS[3]: idempotency key (empty string if unused)
-- ARGV[1]: job_id
-- ARGV[2]: job_json
-- ARGV[3]: idempotency_ttl_sec

local ready_key = KEYS[1]
local job_key = KEYS[2]
local idemp_key = KEYS[3]
local job_id = ARGV[1]
local job_json = ARGV[2]
local ttl_sec = tonumber(ARGV[3])

if idemp_key ~= "" then
  local ok = redis.call("SET", idemp_key, job_id, "NX", "EX", ttl_sec)
  if not ok then
    return {0, redis.call("GET", idemp_key)}
  end
end

redis.call("SET", job_key, job_json)
redis.call("RPUSH", ready_key, job_id)
return {1, job_id}
