-- Atomic promotion of due delayed retries -> ready queue (prevents duplicate promotion across workers)
-- KEYS[1]: delayed zset key
-- KEYS[2]: ready list key
-- ARGV[1]: now_epoch_sec
-- ARGV[2]: batch_limit

local delayed_key = KEYS[1]
local ready_key = KEYS[2]
local now_ts = tonumber(ARGV[1])
local limit = tonumber(ARGV[2])

local due = redis.call("ZRANGEBYSCORE", delayed_key, "-inf", now_ts, "LIMIT", 0, limit)
for _, job_id in ipairs(due) do
  if redis.call("ZREM", delayed_key, job_id) == 1 then
    redis.call("RPUSH", ready_key, job_id)
  end
end
return #due
