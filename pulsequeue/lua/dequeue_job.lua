-- Atomic dequeue from ready list -> processing lease zset (prevents lost jobs on crash)
-- KEYS[1]: ready list key
-- KEYS[2]: processing zset key
-- ARGV[1]: lease_deadline_epoch_sec

local ready_key = KEYS[1]
local processing_key = KEYS[2]
local deadline = tonumber(ARGV[1])

local job_id = redis.call("LPOP", ready_key)
if not job_id then
  return nil
end
redis.call("ZADD", processing_key, deadline, job_id)
return job_id
