#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace lsm {

class CRC32 {
 public:
  static uint32_t Compute(const void* data, size_t length, uint32_t seed = 0) {
    static const std::array<uint32_t, 256> kTable = BuildTable();
    uint32_t crc = ~seed;
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < length; ++i) {
      crc = (crc >> 8) ^ kTable[(crc ^ bytes[i]) & 0xFFu];
    }
    return ~crc;
  }

  static uint32_t Compute(const std::string& s) {
    return Compute(s.data(), s.size());
  }

 private:
  static std::array<uint32_t, 256> BuildTable() {
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) {
        c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
      }
      table[i] = c;
    }
    return table;
  }
};

}  // namespace lsm
