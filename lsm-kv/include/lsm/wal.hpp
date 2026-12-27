#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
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

// Append-only Write-Ahead Log with CRC32 framing for crash recovery.
// Frame format: [crc32:4][op:1][klen:4][vlen:4][key_bytes][val_bytes]
class WriteAheadLog {
 public:
  explicit WriteAheadLog(std::filesystem::path path, bool sync_on_write = false);
  ~WriteAheadLog();

  void Append(WalOp op, const std::string& key, const std::string& value);
  void Flush();
  void Reset();

  // Replays valid checksummed frames; stops safely on partial/corrupt tail frames.
  static size_t Replay(const std::filesystem::path& path,
                       const std::function<void(const WalRecord&)>& visitor);

  const std::filesystem::path& Path() const { return path_; }

 private:
  void OpenAppend();

  std::filesystem::path path_;
  bool sync_on_write_;
  std::ofstream out_;
};

}  // namespace lsm
