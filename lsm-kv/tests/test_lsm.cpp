#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "lsm/bloom_filter.hpp"
#include "lsm/lru_cache.hpp"
#include "lsm/lsm_db.hpp"

namespace fs = std::filesystem;

namespace {

void TestBloomFilter() {
  lsm::BloomFilter bf(2000, 10);
  for (int i = 0; i < 2000; ++i) {
    bf.Add("key_" + std::to_string(i));
  }
  // 0% false negatives guaranteed
  for (int i = 0; i < 2000; ++i) {
    assert(bf.MayContain("key_" + std::to_string(i)));
  }
  // Check roundtrip serialization
  std::string raw = bf.Serialize();
  auto restored = lsm::BloomFilter::Deserialize(raw.data(), raw.size());
  int false_positives = 0;
  for (int i = 2000; i < 12000; ++i) {
    if (restored.MayContain("key_" + std::to_string(i))) {
      ++false_positives;
    }
  }
  double fpr = static_cast<double>(false_positives) / 10000.0;
  assert(fpr < 0.02);  // theoretical ~0.82% at 10 bits/key
  std::cout << "[PASS] TestBloomFilter (FPR=" << (fpr * 100.0) << "%)\n";
}

void TestLRUCache() {
  lsm::LRUCache<std::string, std::string> cache(2);
  cache.Put("a", "1");
  cache.Put("b", "2");
  assert(cache.Get("a").value() == "1");  // 'a' becomes MRU
  cache.Put("c", "3");                    // evicts 'b'
  assert(!cache.Get("b").has_value());
  assert(cache.Get("a").value() == "1");
  assert(cache.Get("c").value() == "3");
  assert(cache.Evictions() == 1);
  std::cout << "[PASS] TestLRUCache\n";
}

void TestCrudFlushCompactionAndScan() {
  fs::path dir = fs::temp_directory_path() / "lsm_kv_test_crud";
  fs::remove_all(dir);

  lsm::DBOptions opts;
  opts.memtable_max_bytes = 2048;  // frequent flushes
  opts.compaction_trigger = 3;
  opts.lru_cache_capacity = 64;

  {
    lsm::LSMDB db(dir, opts);
    for (int i = 0; i < 500; ++i) {
      std::string k = "user:" + std::string(4 - std::to_string(i).size(), '0') + std::to_string(i);
      db.Put(k, "val_v1_" + std::to_string(i));
    }
    // Overwrite subset and delete subset
    for (int i = 0; i < 100; ++i) {
      std::string k = "user:" + std::string(4 - std::to_string(i).size(), '0') + std::to_string(i);
      db.Put(k, "val_v2_" + std::to_string(i));
    }
    for (int i = 100; i < 150; ++i) {
      std::string k = "user:" + std::string(4 - std::to_string(i).size(), '0') + std::to_string(i);
      db.Delete(k);
    }
    db.FlushMemTable();
    db.Compact();
    db.ClearCache();

    for (int i = 0; i < 100; ++i) {
      std::string k = "user:" + std::string(4 - std::to_string(i).size(), '0') + std::to_string(i);
      assert(db.Get(k).value() == "val_v2_" + std::to_string(i));
    }
    for (int i = 100; i < 150; ++i) {
      std::string k = "user:" + std::string(4 - std::to_string(i).size(), '0') + std::to_string(i);
      assert(!db.Get(k).has_value());
    }
    for (int i = 150; i < 500; ++i) {
      std::string k = "user:" + std::string(4 - std::to_string(i).size(), '0') + std::to_string(i);
      assert(db.Get(k).value() == "val_v1_" + std::to_string(i));
    }

    auto range = db.Scan("user:0095", "user:0155");
    assert(range.size() == 11);  // 0095..0099 (5) + 0150..0155 (6)
    assert(range.front().first == "user:0095");
    assert(range.back().first == "user:0155");

    auto stats = db.Stats();
    assert(stats.sstable_count == 1);
    assert(stats.compactions >= 1);
  }

  // Reopen from disk and verify persistence
  {
    lsm::LSMDB db(dir, opts);
    assert(db.Get("user:0042").value() == "val_v2_42");
    assert(!db.Get("user:0120").has_value());
    assert(db.Get("user:0499").value() == "val_v1_499");
  }

  fs::remove_all(dir);
  std::cout << "[PASS] TestCrudFlushCompactionAndScan\n";
}

void TestWalCrashRecoveryWithCorruptTail() {
  fs::path dir = fs::temp_directory_path() / "lsm_kv_test_wal";
  fs::remove_all(dir);

  lsm::DBOptions opts;
  opts.memtable_max_bytes = 10 * 1024 * 1024;  // keep in MemTable (no flush)
  opts.wal_sync_on_write = true;

  {
    lsm::LSMDB db(dir, opts);
    for (int i = 0; i < 120; ++i) {
      db.Put("wal_k_" + std::to_string(i), "wal_v_" + std::to_string(i));
    }
    db.Delete("wal_k_10");
  }

  // Simulate partial/corrupt crash write at tail of active.wal
  {
    std::ofstream corrupt(dir / "active.wal", std::ios::binary | std::ios::app);
    const char garbage[] = "\xDE\xAD\xBE\xEF\x01\x09\x00\x00\x00part";
    corrupt.write(garbage, sizeof(garbage) - 1);
  }

  // Reopen and confirm all 121 valid WAL ops recover cleanly and corrupt tail is ignored
  {
    lsm::LSMDB db(dir, opts);
    auto stats = db.Stats();
    assert(stats.wal_recovered_records == 121);
    assert(!db.Get("wal_k_10").has_value());
    assert(db.Get("wal_k_0").value() == "wal_v_0");
    assert(db.Get("wal_k_119").value() == "wal_v_119");
  }

  fs::remove_all(dir);
  std::cout << "[PASS] TestWalCrashRecoveryWithCorruptTail\n";
}

}  // namespace

int main() {
  TestBloomFilter();
  TestLRUCache();
  TestCrudFlushCompactionAndScan();
  TestWalCrashRecoveryWithCorruptTail();
  std::cout << "ALL LSM-KV TESTS PASSED!\n";
  return 0;
}
