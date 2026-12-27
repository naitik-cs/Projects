#include "lsm/lsm_db.hpp"

#include <algorithm>
#include <cstdio>
#include <iomanip>
#include <sstream>

namespace lsm {

namespace {

std::filesystem::path SSTablePath(const std::filesystem::path& dir, uint64_t id) {
  std::ostringstream oss;
  oss << "sst_" << std::setw(6) << std::setfill('0') << id << ".sst";
  return dir / oss.str();
}

}  // namespace

LSMDB::LSMDB(std::filesystem::path dir, DBOptions options)
    : dir_(std::move(dir)), options_(options), cache_(options.lru_cache_capacity) {
  std::filesystem::create_directories(dir_);
  LoadExistingTables();

  const auto wal_path = dir_ / "active.wal";
  wal_recovered_records_ = WriteAheadLog::Replay(wal_path, [&](const WalRecord& rec) {
    if (rec.op == WalOp::kPut) {
      memtable_[rec.key] = Entry{rec.value, false};
      memtable_bytes_ += rec.key.size() + rec.value.size();
    } else {
      memtable_[rec.key] = Entry{"", true};
      memtable_bytes_ += rec.key.size();
    }
  });
  wal_ = std::make_unique<WriteAheadLog>(wal_path, options_.wal_sync_on_write);
}

LSMDB::~LSMDB() {
  std::lock_guard<std::mutex> lock(mu_);
  if (wal_) {
    wal_->Flush();
  }
}

void LSMDB::LoadExistingTables() {
  std::vector<std::pair<uint64_t, std::filesystem::path>> found;
  for (const auto& entry : std::filesystem::directory_iterator(dir_)) {
    if (!entry.is_regular_file()) continue;
    const auto name = entry.path().filename().string();
    if (name.rfind("sst_", 0) == 0 && entry.path().extension() == ".sst") {
      uint64_t id = std::stoull(name.substr(4, name.size() - 8));
      found.emplace_back(id, entry.path());
    }
  }
  std::sort(found.begin(), found.end());
  for (const auto& [id, p] : found) {
    sstables_.push_back(SSTable::Open(p, id, options_.enable_bloom_filters));
    next_sstable_id_ = std::max(next_sstable_id_, id + 1);
  }
}

void LSMDB::Put(const std::string& key, const std::string& value) {
  std::lock_guard<std::mutex> lock(mu_);
  wal_->Append(WalOp::kPut, key, value);
  auto it = memtable_.find(key);
  if (it != memtable_.end()) {
    memtable_bytes_ -= it->second.value.size();
    it->second = Entry{value, false};
    memtable_bytes_ += value.size();
  } else {
    memtable_.emplace(key, Entry{value, false});
    memtable_bytes_ += key.size() + value.size();
  }
  cache_.Put(key, value);

  if (memtable_bytes_ >= options_.memtable_max_bytes) {
    FlushMemTableLocked();
  }
}

void LSMDB::Delete(const std::string& key) {
  std::lock_guard<std::mutex> lock(mu_);
  wal_->Append(WalOp::kDelete, key, "");
  memtable_[key] = Entry{"", true};
  memtable_bytes_ += key.size() + 1;
  cache_.Erase(key);

  if (memtable_bytes_ >= options_.memtable_max_bytes) {
    FlushMemTableLocked();
  }
}

std::optional<std::string> LSMDB::Get(const std::string& key) {
  std::lock_guard<std::mutex> lock(mu_);

  if (auto cached = cache_.Get(key); cached.has_value()) {
    return cached;
  }

  // 1. Check active MemTable first
  auto it = memtable_.find(key);
  if (it != memtable_.end()) {
    if (it->second.tombstone) return std::nullopt;
    cache_.Put(key, it->second.value);
    return it->second.value;
  }

  // 2. Search SSTables newest -> oldest
  for (auto rit = sstables_.rbegin(); rit != sstables_.rend(); ++rit) {
    auto found = rit->Get(key, &sstable_disk_reads_, &bloom_skips_);
    if (found.has_value()) {
      if (found->tombstone) return std::nullopt;
      cache_.Put(key, found->value);
      return found->value;
    }
  }
  return std::nullopt;
}

std::vector<std::pair<std::string, std::string>> LSMDB::Scan(const std::string& start_key,
                                                             const std::string& end_key) {
  std::lock_guard<std::mutex> lock(mu_);
  std::map<std::string, Entry> merged;

  // Apply oldest -> newest so newer entries shadow older ones
  for (const auto& sst : sstables_) {
    if (sst.EntryCount() == 0 || sst.MaxKey() < start_key || sst.MinKey() > end_key) {
      continue;
    }
    for (auto& [k, e] : sst.ReadAll()) {
      if (k >= start_key && k <= end_key) {
        merged[k] = std::move(e);
      }
    }
  }
  for (auto it = memtable_.lower_bound(start_key);
       it != memtable_.end() && it->first <= end_key; ++it) {
    merged[it->first] = it->second;
  }

  std::vector<std::pair<std::string, std::string>> result;
  for (auto& [k, e] : merged) {
    if (!e.tombstone) {
      result.emplace_back(k, std::move(e.value));
    }
  }
  return result;
}

void LSMDB::FlushMemTable() {
  std::lock_guard<std::mutex> lock(mu_);
  FlushMemTableLocked();
}

void LSMDB::FlushMemTableLocked() {
  if (memtable_.empty()) return;
  const uint64_t id = next_sstable_id_++;
  const auto path = SSTablePath(dir_, id);
  sstables_.push_back(SSTable::Write(path, id, memtable_, options_.enable_bloom_filters,
                                     options_.bloom_bits_per_key));
  memtable_.clear();
  memtable_bytes_ = 0;
  wal_->Reset();

  if (options_.compaction_trigger > 0 && sstables_.size() >= options_.compaction_trigger) {
    CompactLocked();
  }
}

void LSMDB::Compact() {
  std::lock_guard<std::mutex> lock(mu_);
  CompactLocked();
}

void LSMDB::CompactLocked() {
  if (sstables_.size() <= 1) return;

  std::map<std::string, Entry> merged;
  for (const auto& sst : sstables_) {
    for (auto& [k, e] : sst.ReadAll()) {
      merged[k] = std::move(e);
    }
  }
  // Drop tombstones during full bottom-level compaction
  for (auto it = merged.begin(); it != merged.end();) {
    if (it->second.tombstone) {
      it = merged.erase(it);
    } else {
      ++it;
    }
  }

  std::vector<std::filesystem::path> old_paths;
  for (const auto& sst : sstables_) {
    old_paths.push_back(sst.Path());
  }

  std::vector<SSTable> next_tables;
  if (!merged.empty()) {
    const uint64_t id = next_sstable_id_++;
    next_tables.push_back(SSTable::Write(SSTablePath(dir_, id), id, merged,
                                         options_.enable_bloom_filters,
                                         options_.bloom_bits_per_key));
  }

  sstables_ = std::move(next_tables);
  for (const auto& p : old_paths) {
    std::error_code ec;
    std::filesystem::remove(p, ec);
  }
  ++compactions_;
}

void LSMDB::ClearCache() {
  std::lock_guard<std::mutex> lock(mu_);
  cache_.Clear();
}

void LSMDB::ResetReadCounters() {
  std::lock_guard<std::mutex> lock(mu_);
  cache_.ResetCounters();
  bloom_skips_ = 0;
  sstable_disk_reads_ = 0;
}

DBStats LSMDB::Stats() const {
  std::lock_guard<std::mutex> lock(mu_);
  DBStats s;
  s.memtable_entries = memtable_.size();
  s.memtable_bytes = memtable_bytes_;
  s.sstable_count = sstables_.size();
  for (const auto& sst : sstables_) {
    s.total_sstable_bytes += sst.FileSizeBytes();
  }
  s.cache_hits = cache_.Hits();
  s.cache_misses = cache_.Misses();
  s.cache_evictions = cache_.Evictions();
  s.bloom_skips = bloom_skips_;
  s.sstable_disk_reads = sstable_disk_reads_;
  s.compactions = compactions_;
  s.wal_recovered_records = wal_recovered_records_;
  return s;
}

}  // namespace lsm
