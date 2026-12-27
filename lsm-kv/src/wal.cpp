#include "lsm/wal.hpp"

#include <stdexcept>
#include <vector>

#include "lsm/crc32.hpp"

namespace lsm {

WriteAheadLog::WriteAheadLog(std::filesystem::path path, bool sync_on_write)
    : path_(std::move(path)), sync_on_write_(sync_on_write) {
  OpenAppend();
}

WriteAheadLog::~WriteAheadLog() {
  if (out_.is_open()) {
    out_.flush();
    out_.close();
  }
}

void WriteAheadLog::OpenAppend() {
  if (out_.is_open()) out_.close();
  out_.open(path_, std::ios::binary | std::ios::app);
  if (!out_) {
    throw std::runtime_error("Failed to open WAL for append: " + path_.string());
  }
}

void WriteAheadLog::Append(WalOp op, const std::string& key, const std::string& value) {
  const uint8_t op_byte = static_cast<uint8_t>(op);
  const uint32_t klen = static_cast<uint32_t>(key.size());
  const uint32_t vlen = static_cast<uint32_t>(value.size());

  std::string payload;
  payload.reserve(1 + 4 + 4 + klen + vlen);
  payload.push_back(static_cast<char>(op_byte));
  payload.append(reinterpret_cast<const char*>(&klen), sizeof(klen));
  payload.append(reinterpret_cast<const char*>(&vlen), sizeof(vlen));
  payload.append(key);
  payload.append(value);

  const uint32_t crc = CRC32::Compute(payload);
  out_.write(reinterpret_cast<const char*>(&crc), sizeof(crc));
  out_.write(payload.data(), static_cast<std::streamsize>(payload.size()));
  if (sync_on_write_) {
    out_.flush();
  }
}

void WriteAheadLog::Flush() {
  if (out_.is_open()) {
    out_.flush();
  }
}

void WriteAheadLog::Reset() {
  if (out_.is_open()) {
    out_.close();
  }
  std::ofstream trunc(path_, std::ios::binary | std::ios::trunc);
  trunc.close();
  OpenAppend();
}

size_t WriteAheadLog::Replay(const std::filesystem::path& path,
                             const std::function<void(const WalRecord&)>& visitor) {
  if (!std::filesystem::exists(path)) {
    return 0;
  }
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return 0;
  }

  size_t recovered = 0;
  while (true) {
    uint32_t stored_crc = 0;
    if (!in.read(reinterpret_cast<char*>(&stored_crc), sizeof(stored_crc))) {
      break;
    }

    uint8_t op_byte = 0;
    uint32_t klen = 0;
    uint32_t vlen = 0;
    if (!in.read(reinterpret_cast<char*>(&op_byte), sizeof(op_byte)) ||
        !in.read(reinterpret_cast<char*>(&klen), sizeof(klen)) ||
        !in.read(reinterpret_cast<char*>(&vlen), sizeof(vlen))) {
      break;  // truncated tail frame after crash
    }

    // Sanity limit against corrupt header lengths
    if (klen > (64u * 1024u * 1024u) || vlen > (64u * 1024u * 1024u)) {
      break;
    }

    std::string key(klen, '\0');
    std::string value(vlen, '\0');
    if ((klen > 0 && !in.read(key.data(), static_cast<std::streamsize>(klen))) ||
        (vlen > 0 && !in.read(value.data(), static_cast<std::streamsize>(vlen)))) {
      break;  // truncated payload after crash
    }

    std::string payload;
    payload.reserve(1 + 4 + 4 + klen + vlen);
    payload.push_back(static_cast<char>(op_byte));
    payload.append(reinterpret_cast<const char*>(&klen), sizeof(klen));
    payload.append(reinterpret_cast<const char*>(&vlen), sizeof(vlen));
    payload.append(key);
    payload.append(value);

    if (CRC32::Compute(payload) != stored_crc) {
      break;  // corrupted tail frame
    }
    if (op_byte != static_cast<uint8_t>(WalOp::kPut) &&
        op_byte != static_cast<uint8_t>(WalOp::kDelete)) {
      break;
    }

    visitor(WalRecord{static_cast<WalOp>(op_byte), std::move(key), std::move(value)});
    ++recovered;
  }
  return recovered;
}

}  // namespace lsm
