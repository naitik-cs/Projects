#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace lsm {

// Space-efficient Bloom Filter using Kirsch-Mitzenmacher double hashing.
class BloomFilter {
 public:
  BloomFilter() = default;

  BloomFilter(size_t expected_keys, size_t bits_per_key = 10) {
    size_t num_bits = std::max<size_t>(64, expected_keys * bits_per_key);
    // Round up to multiple of 8
    num_bits = ((num_bits + 7) / 8) * 8;
    bits_.assign(num_bits / 8, 0);
    num_bits_ = num_bits;
    num_hashes_ = static_cast<uint8_t>(
        std::clamp<int>(static_cast<int>(std::round(bits_per_key * 0.693147)), 1, 16));
  }

  void Add(const std::string& key) {
    if (num_bits_ == 0) return;
    uint64_t h1 = Hash1(key);
    uint64_t h2 = Hash2(key);
    for (uint8_t i = 0; i < num_hashes_; ++i) {
      size_t bit_pos = static_cast<size_t>((h1 + static_cast<uint64_t>(i) * h2) % num_bits_);
      bits_[bit_pos / 8] |= static_cast<uint8_t>(1u << (bit_pos % 8));
    }
  }

  bool MayContain(const std::string& key) const {
    if (num_bits_ == 0) return true;
    uint64_t h1 = Hash1(key);
    uint64_t h2 = Hash2(key);
    for (uint8_t i = 0; i < num_hashes_; ++i) {
      size_t bit_pos = static_cast<size_t>((h1 + static_cast<uint64_t>(i) * h2) % num_bits_);
      if ((bits_[bit_pos / 8] & static_cast<uint8_t>(1u << (bit_pos % 8))) == 0) {
        return false;
      }
    }
    return true;
  }

  // Serialization: [num_hashes:1][num_bytes:4][raw_bytes...]
  std::string Serialize() const {
    std::string out;
    out.reserve(5 + bits_.size());
    out.push_back(static_cast<char>(num_hashes_));
    uint32_t len = static_cast<uint32_t>(bits_.size());
    out.append(reinterpret_cast<const char*>(&len), sizeof(len));
    out.append(reinterpret_cast<const char*>(bits_.data()), bits_.size());
    return out;
  }

  static BloomFilter Deserialize(const char* data, size_t size) {
    BloomFilter bf;
    if (size < 5) return bf;
    bf.num_hashes_ = static_cast<uint8_t>(data[0]);
    uint32_t len = 0;
    std::copy_n(data + 1, sizeof(len), reinterpret_cast<char*>(&len));
    if (5 + len > size) return BloomFilter();
    bf.bits_.assign(reinterpret_cast<const uint8_t*>(data + 5),
                    reinterpret_cast<const uint8_t*>(data + 5 + len));
    bf.num_bits_ = static_cast<size_t>(len) * 8;
    return bf;
  }

  size_t BitCount() const { return num_bits_; }
  uint8_t HashCount() const { return num_hashes_; }

 private:
  // FNV-1a 64-bit
  static uint64_t Hash1(const std::string& key) {
    uint64_t h = 14695981039346656037ull;
    for (unsigned char c : key) {
      h ^= c;
      h *= 1099511628211ull;
    }
    return h;
  }

  // SplitMix64 avalanche on polynomial rolling hash
  static uint64_t Hash2(const std::string& key) {
    uint64_t h = 0x9e3779b97f4a7c15ull;
    for (unsigned char c : key) {
      h = (h * 1315423911ull) ^ (static_cast<uint64_t>(c) + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2));
    }
    h ^= h >> 30;
    h *= 0xbf58476d1ce4e5b9ull;
    h ^= h >> 27;
    h *= 0x94d049bb133111ebull;
    h ^= h >> 31;
    return h | 1ull;  // ensure odd step
  }

  std::vector<uint8_t> bits_;
  size_t num_bits_ = 0;
  uint8_t num_hashes_ = 0;
};

}  // namespace lsm
