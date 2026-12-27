#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "lsm/bloom_filter.hpp"

namespace lsm {

struct Entry {
  std::string value;
  bool tombstone = false;
};

struct IndexEntry {
  std::string key;
  uint64_t offset = 0;
};

// Immutable Sorted String Table on disk with sparse key index & embedded Bloom filter.
class SSTable {
 public:
  static constexpr uint64_t kMagic = 0x4C534D5353543031ull;  // "LSMSST01"
  static constexpr size_t kIndexStride = 16;

  SSTable(std::filesystem::path path, uint64_t id, bool enable_bloom = true);

  // Writes sorted entries to a new SSTable file and returns an opened SSTable handle.
  static SSTable Write(const std::filesystem::path& path,
                       uint64_t id,
                       const std::map<std::string, Entry>& entries,
                       bool enable_bloom = true,
                       size_t bloom_bits_per_key = 10);

  // Loads index + Bloom filter metadata from an existing SSTable file.
  static SSTable Open(const std::filesystem::path& path, uint64_t id, bool enable_bloom = true);

  // Point lookup: checks key range + Bloom filter before performing bounded disk scan.
  std::optional<Entry> Get(const std::string& key,
                           uint64_t* disk_reads_out = nullptr,
                           uint64_t* bloom_skips_out = nullptr) const;

  // Reads all entries (used during compaction and range scans).
  std::vector<std::pair<std::string, Entry>> ReadAll() const;

  uint64_t Id() const { return id_; }
  const std::filesystem::path& Path() const { return path_; }
  uint64_t EntryCount() const { return entry_count_; }
  uint64_t FileSizeBytes() const;
  const std::string& MinKey() const { return min_key_; }
  const std::string& MaxKey() const { return max_key_; }

 private:
  std::filesystem::path path_;
  uint64_t id_ = 0;
  bool enable_bloom_ = true;
  uint64_t entry_count_ = 0;
  uint64_t data_end_offset_ = 0;
  std::string min_key_;
  std::string max_key_;
  std::vector<IndexEntry> sparse_index_;
  BloomFilter bloom_;
};

}  // namespace lsm
