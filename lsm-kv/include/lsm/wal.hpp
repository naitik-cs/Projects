#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace lsm {

enum class WalOp : uint8_t {
  kPut = 1,
  kDelete = 2,
};

struct WalRecord {
  WalOp op;
  std::string key;
  std::string value;
};

// Append-only Write-Ahead Log with CRC32 framing and optional POSIX fsync() durability.
// Frame format: [crc32:4][op:1][klen:4][vlen:4][key_bytes][val_bytes]
class WriteAheadLog {
 public:
  explicit WriteAheadLog(std::filesystem::path path, bool sync_on_write = false);
  ~WriteAheadLog();

  WriteAheadLog(const WriteAheadLog&) = delete;
  WriteAheadLog& operator=(const WriteAheadLog&) = delete;

  void Append(WalOp op, const std::string& key, const std::string& value);
  void Sync();
  void Flush();
  void Reset();

  // Replays valid checksummed frames; stops safely on partial/corrupt tail frames.
  static size_t Replay(const std::filesystem::path& path,
                       const std::function<void(const WalRecord&)>& visitor);

  const std::filesystem::path& Path() const { return path_; }

 private:
  void OpenAppend();
  void WriteAll(const char* buf, size_t len);

  std::filesystem::path path_;
  bool sync_on_write_;
  int fd_ = -1;
};

}  // namespace lsm
