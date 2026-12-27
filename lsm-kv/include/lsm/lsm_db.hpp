#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "lsm/lru_cache.hpp"
#include "lsm/sstable.hpp"
#include "lsm/wal.hpp"

namespace lsm {

struct DBOptions {
  size_t memtable_max_bytes = 256 * 1024;  // 256 KB flush threshold
  size_t lru_cache_capacity = 4096;        // cached hot keys
  size_t compaction_trigger = 4;           // compact when SSTable count >= trigger
  bool enable_bloom_filters = true;
  size_t bloom_bits_per_key = 10;
  bool wal_sync_on_write = false;
};

struct DBStats {
  size_t memtable_entries = 0;
  size_t memtable_bytes = 0;
  size_t sstable_count = 0;
  uint64_t total_sstable_bytes = 0;
  uint64_t cache_hits = 0;
  uint64_t cache_misses = 0;
  uint64_t cache_evictions = 0;
  uint64_t bloom_skips = 0;
  uint64_t sstable_disk_reads = 0;
  uint64_t compactions = 0;
  uint64_t wal_recovered_records = 0;
};

// Crash-safe Log-Structured Merge-Tree Key-Value Storage Engine.
class LSMDB {
 public:
  LSMDB(std::filesystem::path dir, DBOptions options = {});
  ~LSMDB();

  void Put(const std::string& key, const std::string& value);
  std::optional<std::string> Get(const std::string& key);
  void Delete(const std::string& key);

  // Ordered inclusive range scan [start_key, end_key].
  std::vector<std::pair<std::string, std::string>> Scan(const std::string& start_key,
                                                        const std::string& end_key);

  void FlushMemTable();
  void Compact();
  void ClearCache();
  void ResetReadCounters();

  DBStats Stats() const;

 private:
  void FlushMemTableLocked();
  void CompactLocked();
  void LoadExistingTables();

  std::filesystem::path dir_;
  DBOptions options_;
  mutable std::mutex mu_;

  std::map<std::string, Entry> memtable_;
  size_t memtable_bytes_ = 0;
  std::unique_ptr<WriteAheadLog> wal_;
  std::vector<SSTable> sstables_;  // sorted oldest -> newest
  uint64_t next_sstable_id_ = 1;

  LRUCache<std::string, std::string> cache_;
  uint64_t bloom_skips_ = 0;
  uint64_t sstable_disk_reads_ = 0;
  uint64_t compactions_ = 0;
  uint64_t wal_recovered_records_ = 0;
};

}  // namespace lsm
