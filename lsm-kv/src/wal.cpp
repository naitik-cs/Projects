#include "lsm/wal.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>

#include "lsm/crc32.hpp"

namespace lsm {

WriteAheadLog::WriteAheadLog(std::filesystem::path path, bool sync_on_write)
    : path_(std::move(path)), sync_on_write_(sync_on_write) {
  OpenAppend();
}

WriteAheadLog::~WriteAheadLog() {
  if (fd_ >= 0) {
    if (sync_on_write_) {
      ::fsync(fd_);
    }
    ::close(fd_);
    fd_ = -1;
  }
}

void WriteAheadLog::OpenAppend() {
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
  fd_ = ::open(path_.c_str(), O_CREAT | O_WRONLY | O_APPEND, 0644);
  if (fd_ < 0) {
    throw std::runtime_error("Failed to open WAL for append: " + path_.string() + " (" +
                             std::strerror(errno) + ")");
  }
}

void WriteAheadLog::WriteAll(const char* buf, size_t len) {
  size_t written = 0;
  while (written < len) {
    ssize_t n = ::write(fd_, buf + written, len - written);
    if (n < 0) {
      if (errno == EINTR) continue;
      throw std::runtime_error("WAL write failed: " + std::string(std::strerror(errno)));
    }
    written += static_cast<size_t>(n);
  }
}

void WriteAheadLog::Append(WalOp op, const std::string& key, const std::string& value) {
  const uint8_t op_byte = static_cast<uint8_t>(op);
  const uint32_t klen = static_cast<uint32_t>(key.size());
  const uint32_t vlen = static_cast<uint32_t>(value.size());

  std::string frame;
  frame.reserve(4 + 1 + 4 + 4 + klen + vlen);
  frame.resize(4);  // placeholder for CRC32
  frame.push_back(static_cast<char>(op_byte));
  frame.append(reinterpret_cast<const char*>(&klen), sizeof(klen));
  frame.append(reinterpret_cast<const char*>(&vlen), sizeof(vlen));
  frame.append(key);
  frame.append(value);

  const uint32_t crc = CRC32::Compute(frame.data() + 4, frame.size() - 4);
  std::memcpy(frame.data(), &crc, sizeof(crc));

  WriteAll(frame.data(), frame.size());
  if (sync_on_write_ && ::fsync(fd_) < 0) {
    throw std::runtime_error("WAL fsync failed: " + std::string(std::strerror(errno)));
  }
}

void WriteAheadLog::Sync() {
  if (fd_ >= 0 && ::fsync(fd_) < 0) {
    throw std::runtime_error("WAL fsync failed: " + std::string(std::strerror(errno)));
  }
}

void WriteAheadLog::Flush() {
  if (fd_ >= 0 && sync_on_write_ && ::fsync(fd_) < 0) {
    throw std::runtime_error("WAL fsync failed: " + std::string(std::strerror(errno)));
  }
}

void WriteAheadLog::Reset() {
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
  fd_ = ::open(path_.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_APPEND, 0644);
  if (fd_ < 0) {
    throw std::runtime_error("Failed to reset WAL: " + path_.string());
  }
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
      break;
    }

    if (klen > (64u * 1024u * 1024u) || vlen > (64u * 1024u * 1024u)) {
      break;
    }

    std::string key(klen, '\0');
    std::string value(vlen, '\0');
    if ((klen > 0 && !in.read(key.data(), static_cast<std::streamsize>(klen))) ||
        (vlen > 0 && !in.read(value.data(), static_cast<std::streamsize>(vlen)))) {
      break;
    }

    std::string payload;
    payload.reserve(1 + 4 + 4 + klen + vlen);
    payload.push_back(static_cast<char>(op_byte));
    payload.append(reinterpret_cast<const char*>(&klen), sizeof(klen));
    payload.append(reinterpret_cast<const char*>(&vlen), sizeof(vlen));
    payload.append(key);
    payload.append(value);

    if (CRC32::Compute(payload) != stored_crc) {
      break;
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
