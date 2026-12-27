#include "lsm/sstable.hpp"

#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace lsm {

namespace {

bool ReadEntry(std::ifstream& in, std::string& key, Entry& entry) {
  uint8_t tomb = 0;
  uint32_t klen = 0;
  uint32_t vlen = 0;
  if (!in.read(reinterpret_cast<char*>(&tomb), sizeof(tomb)) ||
      !in.read(reinterpret_cast<char*>(&klen), sizeof(klen)) ||
      !in.read(reinterpret_cast<char*>(&vlen), sizeof(vlen))) {
    return false;
  }
  key.resize(klen);
  entry.value.resize(vlen);
  entry.tombstone = (tomb != 0);
  if (klen > 0 && !in.read(key.data(), static_cast<std::streamsize>(klen))) return false;
  if (vlen > 0 && !in.read(entry.value.data(), static_cast<std::streamsize>(vlen))) return false;
  return true;
}

}  // namespace

SSTable::SSTable(std::filesystem::path path, uint64_t id, bool enable_bloom)
    : path_(std::move(path)), id_(id), enable_bloom_(enable_bloom) {}

SSTable SSTable::Write(const std::filesystem::path& path,
                       uint64_t id,
                       const std::map<std::string, Entry>& entries,
                       bool enable_bloom,
                       size_t bloom_bits_per_key) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    throw std::runtime_error("Failed to create SSTable: " + path.string());
  }

  SSTable sst(path, id, enable_bloom);
  sst.entry_count_ = entries.size();
  sst.bloom_ = BloomFilter(std::max<size_t>(1, entries.size()), bloom_bits_per_key);

  size_t idx = 0;
  for (const auto& [key, entry] : entries) {
    if (idx == 0) sst.min_key_ = key;
    sst.max_key_ = key;

    const uint64_t offset = static_cast<uint64_t>(out.tellp());
    if (idx % kIndexStride == 0) {
      sst.sparse_index_.push_back(IndexEntry{key, offset});
    }
    sst.bloom_.Add(key);

    const uint8_t tomb = entry.tombstone ? 1u : 0u;
    const uint32_t klen = static_cast<uint32_t>(key.size());
    const uint32_t vlen = static_cast<uint32_t>(entry.value.size());
    out.write(reinterpret_cast<const char*>(&tomb), sizeof(tomb));
    out.write(reinterpret_cast<const char*>(&klen), sizeof(klen));
    out.write(reinterpret_cast<const char*>(&vlen), sizeof(vlen));
    out.write(key.data(), static_cast<std::streamsize>(klen));
    out.write(entry.value.data(), static_cast<std::streamsize>(vlen));
    ++idx;
  }

  const uint64_t index_offset = static_cast<uint64_t>(out.tellp());
  sst.data_end_offset_ = index_offset;

  // Write min_key, max_key, and sparse index
  auto write_str = [&](const std::string& s) {
    uint32_t n = static_cast<uint32_t>(s.size());
    out.write(reinterpret_cast<const char*>(&n), sizeof(n));
    out.write(s.data(), static_cast<std::streamsize>(n));
  };
  write_str(sst.min_key_);
  write_str(sst.max_key_);

  const uint32_t index_count = static_cast<uint32_t>(sst.sparse_index_.size());
  out.write(reinterpret_cast<const char*>(&index_count), sizeof(index_count));
  for (const auto& ie : sst.sparse_index_) {
    write_str(ie.key);
    out.write(reinterpret_cast<const char*>(&ie.offset), sizeof(ie.offset));
  }

  // Write serialized Bloom filter
  const uint64_t bloom_offset = static_cast<uint64_t>(out.tellp());
  const std::string bloom_bytes = sst.bloom_.Serialize();
  const uint32_t bloom_len = static_cast<uint32_t>(bloom_bytes.size());
  out.write(reinterpret_cast<const char*>(&bloom_len), sizeof(bloom_len));
  out.write(bloom_bytes.data(), static_cast<std::streamsize>(bloom_len));

  // Write fixed 32-byte footer
  const uint64_t magic = kMagic;
  out.write(reinterpret_cast<const char*>(&index_offset), sizeof(index_offset));
  out.write(reinterpret_cast<const char*>(&bloom_offset), sizeof(bloom_offset));
  out.write(reinterpret_cast<const char*>(&sst.entry_count_), sizeof(sst.entry_count_));
  out.write(reinterpret_cast<const char*>(&magic), sizeof(magic));
  out.flush();
  out.close();

  return sst;
}

SSTable SSTable::Open(const std::filesystem::path& path, uint64_t id, bool enable_bloom) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in) {
    throw std::runtime_error("Failed to open SSTable: " + path.string());
  }
  const auto file_size = in.tellg();
  if (file_size < 32) {
    throw std::runtime_error("Corrupt SSTable (too small): " + path.string());
  }

  in.seekg(file_size - std::streamoff(32));
  uint64_t index_offset = 0;
  uint64_t bloom_offset = 0;
  uint64_t entry_count = 0;
  uint64_t magic = 0;
  in.read(reinterpret_cast<char*>(&index_offset), sizeof(index_offset));
  in.read(reinterpret_cast<char*>(&bloom_offset), sizeof(bloom_offset));
  in.read(reinterpret_cast<char*>(&entry_count), sizeof(entry_count));
  in.read(reinterpret_cast<char*>(&magic), sizeof(magic));
  if (magic != kMagic) {
    throw std::runtime_error("Invalid SSTable magic: " + path.string());
  }

  SSTable sst(path, id, enable_bloom);
  sst.entry_count_ = entry_count;
  sst.data_end_offset_ = index_offset;

  auto read_str = [&]() {
    uint32_t n = 0;
    in.read(reinterpret_cast<char*>(&n), sizeof(n));
    std::string s(n, '\0');
    if (n > 0) in.read(s.data(), static_cast<std::streamsize>(n));
    return s;
  };

  in.seekg(static_cast<std::streamoff>(index_offset));
  sst.min_key_ = read_str();
  sst.max_key_ = read_str();
  uint32_t index_count = 0;
  in.read(reinterpret_cast<char*>(&index_count), sizeof(index_count));
  sst.sparse_index_.reserve(index_count);
  for (uint32_t i = 0; i < index_count; ++i) {
    IndexEntry ie;
    ie.key = read_str();
    in.read(reinterpret_cast<char*>(&ie.offset), sizeof(ie.offset));
    sst.sparse_index_.push_back(std::move(ie));
  }

  in.seekg(static_cast<std::streamoff>(bloom_offset));
  uint32_t bloom_len = 0;
  in.read(reinterpret_cast<char*>(&bloom_len), sizeof(bloom_len));
  std::string bloom_bytes(bloom_len, '\0');
  if (bloom_len > 0) {
    in.read(bloom_bytes.data(), static_cast<std::streamsize>(bloom_len));
  }
  sst.bloom_ = BloomFilter::Deserialize(bloom_bytes.data(), bloom_bytes.size());
  return sst;
}

std::optional<Entry> SSTable::Get(const std::string& key,
                                  uint64_t* disk_reads_out,
                                  uint64_t* bloom_skips_out) const {
  if (entry_count_ == 0 || key < min_key_ || key > max_key_) {
    return std::nullopt;
  }

  if (enable_bloom_ && !bloom_.MayContain(key)) {
    if (bloom_skips_out) ++(*bloom_skips_out);
    return std::nullopt;
  }

  // Binary search sparse index for largest index key <= target key
  auto it = std::upper_bound(
      sparse_index_.begin(), sparse_index_.end(), key,
      [](const std::string& target, const IndexEntry& ie) { return target < ie.key; });
  uint64_t start_offset = 0;
  uint64_t end_offset = data_end_offset_;
  if (it != sparse_index_.begin()) {
    auto prev = it - 1;
    start_offset = prev->offset;
  }
  if (it != sparse_index_.end()) {
    end_offset = it->offset;
  }

  if (disk_reads_out) ++(*disk_reads_out);
  std::ifstream in(path_, std::ios::binary);
  if (!in) return std::nullopt;
  in.seekg(static_cast<std::streamoff>(start_offset));

  std::string cur_key;
  Entry cur_entry;
  while (static_cast<uint64_t>(in.tellg()) < end_offset && ReadEntry(in, cur_key, cur_entry)) {
    if (cur_key == key) {
      return cur_entry;
    }
    if (cur_key > key) {
      break;
    }
  }
  return std::nullopt;
}

std::vector<std::pair<std::string, Entry>> SSTable::ReadAll() const {
  std::vector<std::pair<std::string, Entry>> out;
  out.reserve(entry_count_);
  std::ifstream in(path_, std::ios::binary);
  if (!in) return out;
  std::string key;
  Entry entry;
  while (static_cast<uint64_t>(in.tellg()) < data_end_offset_ && ReadEntry(in, key, entry)) {
    out.emplace_back(std::move(key), std::move(entry));
  }
  return out;
}

uint64_t SSTable::FileSizeBytes() const {
  std::error_code ec;
  auto sz = std::filesystem::file_size(path_, ec);
  return ec ? 0 : static_cast<uint64_t>(sz);
}

}  // namespace lsm
