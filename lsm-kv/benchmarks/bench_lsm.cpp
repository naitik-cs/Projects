#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "lsm/lsm_db.hpp"

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

struct LatencyStats {
  double ops_per_sec = 0.0;
  double p50_us = 0.0;
  double p95_us = 0.0;
  double p99_us = 0.0;
};

LatencyStats Summarize(std::vector<double>& latencies_us, double total_sec) {
  std::sort(latencies_us.begin(), latencies_us.end());
  auto pct = [&](double p) {
    size_t idx = std::min(latencies_us.size() - 1,
                          static_cast<size_t>(p * static_cast<double>(latencies_us.size())));
    return latencies_us[idx];
  };
  return LatencyStats{
      static_cast<double>(latencies_us.size()) / total_sec,
      pct(0.50),
      pct(0.95),
      pct(0.99),
  };
}

std::string MakeKey(int i) {
  std::ostringstream oss;
  oss << "k_" << std::setw(8) << std::setfill('0') << i;
  return oss.str();
}

}  // namespace

int main(int argc, char** argv) {
  const std::string json_out = (argc > 1) ? argv[1] : "benchmarks/results.json";
  const int kNumKeys = 50000;
  const int kReadOps = 20000;
  const std::string kVal(128, 'v');

  fs::path dir_bloom = fs::temp_directory_path() / "lsm_bench_bloom";
  fs::path dir_nobloom = fs::temp_directory_path() / "lsm_bench_nobloom";
  fs::remove_all(dir_bloom);
  fs::remove_all(dir_nobloom);

  lsm::DBOptions opts;
  opts.memtable_max_bytes = 512 * 1024;  // 512 KB -> multiple SSTables
  opts.compaction_trigger = 100;         // hold compaction until explicit benchmark step
  opts.lru_cache_capacity = 8192;
  opts.enable_bloom_filters = true;
  opts.bloom_bits_per_key = 10;

  // 1. Sequential write benchmark (50k puts -> flushed into multiple SSTables)
  lsm::LSMDB db(dir_bloom, opts);
  std::vector<double> write_lat;
  write_lat.reserve(kNumKeys);
  auto t0 = Clock::now();
  for (int i = 0; i < kNumKeys; ++i) {
    auto s = Clock::now();
    db.Put(MakeKey(i), kVal);
    auto e = Clock::now();
    write_lat.push_back(std::chrono::duration<double, std::micro>(e - s).count());
  }
  db.FlushMemTable();
  double write_sec = std::chrono::duration<double>(Clock::now() - t0).count();
  auto write_stats = Summarize(write_lat, write_sec);

  // 1b. Per-write POSIX fsync() durable write benchmark (500 keys) for honest durability comparison
  fs::path dir_fsync = fs::temp_directory_path() / "lsm_bench_fsync";
  fs::remove_all(dir_fsync);
  lsm::DBOptions fsync_opts = opts;
  fsync_opts.wal_sync_on_write = true;
  const int kFsyncKeys = 500;
  std::vector<double> fsync_lat;
  fsync_lat.reserve(kFsyncKeys);
  double fsync_sec = 0.0;
  {
    lsm::LSMDB db_fsync(dir_fsync, fsync_opts);
    auto tf0 = Clock::now();
    for (int i = 0; i < kFsyncKeys; ++i) {
      auto s = Clock::now();
      db_fsync.Put(MakeKey(i), kVal);
      auto e = Clock::now();
      fsync_lat.push_back(std::chrono::duration<double, std::micro>(e - s).count());
    }
    fsync_sec = std::chrono::duration<double>(Clock::now() - tf0).count();
  }
  auto fsync_stats = Summarize(fsync_lat, fsync_sec);
  fs::remove_all(dir_fsync);

  // Build identical multi-SSTable dataset WITHOUT Bloom filters
  opts.enable_bloom_filters = false;
  lsm::LSMDB db_nobloom(dir_nobloom, opts);
  for (int i = 0; i < kNumKeys; ++i) {
    db_nobloom.Put(MakeKey(i), kVal);
  }
  db_nobloom.FlushMemTable();

  std::mt19937 rng(42);
  std::uniform_int_distribution<int> hot_dist(0, 4999);
  std::uniform_int_distribution<int> all_dist(0, kNumKeys - 1);

  // 2. Warm LRU cache reads (Zipf-like hot working set)
  db.ClearCache();
  db.ResetReadCounters();
  for (int i = 0; i < 5000; ++i) db.Get(MakeKey(i));  // warm hot keys
  db.ResetReadCounters();

  std::vector<double> warm_lat;
  warm_lat.reserve(kReadOps);
  auto tw0 = Clock::now();
  for (int i = 0; i < kReadOps; ++i) {
    std::string k = MakeKey(hot_dist(rng));
    auto s = Clock::now();
    auto v = db.Get(k);
    auto e = Clock::now();
    (void)v;
    warm_lat.push_back(std::chrono::duration<double, std::micro>(e - s).count());
  }
  double warm_sec = std::chrono::duration<double>(Clock::now() - tw0).count();
  auto warm_stats = Summarize(warm_lat, warm_sec);
  auto warm_db_stats = db.Stats();

  // 3. Cold point reads (cache cleared, random across all 50k keys)
  db.ClearCache();
  db.ResetReadCounters();
  std::vector<double> cold_lat;
  cold_lat.reserve(kReadOps);
  auto tc0 = Clock::now();
  for (int i = 0; i < kReadOps; ++i) {
    std::string k = MakeKey(all_dist(rng));
    auto s = Clock::now();
    auto v = db.Get(k);
    auto e = Clock::now();
    (void)v;
    cold_lat.push_back(std::chrono::duration<double, std::micro>(e - s).count());
  }
  double cold_sec = std::chrono::duration<double>(Clock::now() - tc0).count();
  auto cold_stats = Summarize(cold_lat, cold_sec);

  // 4. Missing-key lookups WITH Bloom filters vs WITHOUT Bloom filters
  // Keys match the [min_key, max_key] range of 1 disjoint SSTable per query ("k_00000123_miss")
  std::vector<std::string> miss_keys;
  miss_keys.reserve(kReadOps);
  for (int i = 0; i < kReadOps; ++i) {
    miss_keys.push_back(MakeKey(all_dist(rng)) + "_miss");
  }

  db.ClearCache();
  db.ResetReadCounters();
  std::vector<double> miss_bloom_lat;
  miss_bloom_lat.reserve(kReadOps);
  auto tb0 = Clock::now();
  for (const auto& k : miss_keys) {
    auto s = Clock::now();
    auto v = db.Get(k);
    auto e = Clock::now();
    (void)v;
    miss_bloom_lat.push_back(std::chrono::duration<double, std::micro>(e - s).count());
  }
  double miss_bloom_sec = std::chrono::duration<double>(Clock::now() - tb0).count();
  auto miss_bloom_stats = Summarize(miss_bloom_lat, miss_bloom_sec);
  auto bloom_db_stats = db.Stats();

  db_nobloom.ClearCache();
  db_nobloom.ResetReadCounters();
  std::vector<double> miss_nobloom_lat;
  miss_nobloom_lat.reserve(kReadOps);
  auto tnb0 = Clock::now();
  for (const auto& k : miss_keys) {
    auto s = Clock::now();
    auto v = db_nobloom.Get(k);
    auto e = Clock::now();
    (void)v;
    miss_nobloom_lat.push_back(std::chrono::duration<double, std::micro>(e - s).count());
  }
  double miss_nobloom_sec = std::chrono::duration<double>(Clock::now() - tnb0).count();
  auto miss_nobloom_stats = Summarize(miss_nobloom_lat, miss_nobloom_sec);
  auto nobloom_db_stats = db_nobloom.Stats();

  // 5. Compaction benchmark: overwrite all 50k keys once to create duplicate SSTables, then compact
  for (int i = 0; i < kNumKeys; ++i) {
    db.Put(MakeKey(i), std::string(128, 'w'));
  }
  db.FlushMemTable();
  auto before_compact = db.Stats();
  auto tcomp0 = Clock::now();
  db.Compact();
  double compact_ms = std::chrono::duration<double, std::milli>(Clock::now() - tcomp0).count();
  auto after_compact = db.Stats();

  double disk_io_saved_pct = 100.0 *
      (1.0 - static_cast<double>(bloom_db_stats.sstable_disk_reads) /
                 std::max<double>(1.0, static_cast<double>(nobloom_db_stats.sstable_disk_reads)));
  double bloom_speedup = miss_bloom_stats.ops_per_sec / miss_nobloom_stats.ops_per_sec;
  double space_reclaimed_pct = 100.0 *
      (1.0 - static_cast<double>(after_compact.total_sstable_bytes) /
                 std::max<double>(1.0, static_cast<double>(before_compact.total_sstable_bytes)));

  std::cout << std::fixed << std::setprecision(2);
  std::cout << "=== LSM-KV BENCHMARK RESULTS ===\n";
  std::cout << "Sequential Writes (50k, buffered WAL): " << write_stats.ops_per_sec << " ops/s | p50=" << write_stats.p50_us << "us p99=" << write_stats.p99_us << "us\n";
  std::cout << "Durable Writes (500, POSIX fsync=on):  " << fsync_stats.ops_per_sec << " ops/s | p50=" << fsync_stats.p50_us << "us p99=" << fsync_stats.p99_us << "us\n";
  std::cout << "Warm LRU Cache Reads (20k):  " << warm_stats.ops_per_sec << " ops/s | p50=" << warm_stats.p50_us << "us p99=" << warm_stats.p99_us << "us (hits=" << warm_db_stats.cache_hits << ")\n";
  std::cout << "Uncached Point Reads (20k):  " << cold_stats.ops_per_sec << " ops/s | p50=" << cold_stats.p50_us << "us p99=" << cold_stats.p99_us << "us\n";
  std::cout << "Missing Keys (Bloom ON):     " << miss_bloom_stats.ops_per_sec << " ops/s | disk_reads=" << bloom_db_stats.sstable_disk_reads << " bloom_skips=" << bloom_db_stats.bloom_skips << "\n";
  std::cout << "Missing Keys (Bloom OFF):    " << miss_nobloom_stats.ops_per_sec << " ops/s | disk_reads=" << nobloom_db_stats.sstable_disk_reads << "\n";
  std::cout << "Bloom Filter Impact:         " << disk_io_saved_pct << "% disk reads eliminated | " << bloom_speedup << "x throughput speedup\n";
  std::cout << "Compaction (" << before_compact.sstable_count << " -> " << after_compact.sstable_count << " SST): "
            << compact_ms << " ms | " << (before_compact.total_sstable_bytes / 1048576.0) << " MB -> "
            << (after_compact.total_sstable_bytes / 1048576.0) << " MB (" << space_reclaimed_pct << "% reclaimed)\n";

  // Write JSON results
  fs::create_directories(fs::path(json_out).parent_path());
  std::ofstream jf(json_out);
  jf << std::fixed << std::setprecision(2);
  jf << "{\n"
     << "  \"num_keys\": " << kNumKeys << ",\n"
     << "  \"read_ops\": " << kReadOps << ",\n"
     << "  \"write\": {\"ops_per_sec\": " << write_stats.ops_per_sec << ", \"p50_us\": " << write_stats.p50_us << ", \"p95_us\": " << write_stats.p95_us << ", \"p99_us\": " << write_stats.p99_us << "},\n"
     << "  \"write_fsync\": {\"ops_per_sec\": " << fsync_stats.ops_per_sec << ", \"p50_us\": " << fsync_stats.p50_us << ", \"p95_us\": " << fsync_stats.p95_us << ", \"p99_us\": " << fsync_stats.p99_us << "},\n"
     << "  \"warm_read\": {\"ops_per_sec\": " << warm_stats.ops_per_sec << ", \"p50_us\": " << warm_stats.p50_us << ", \"p95_us\": " << warm_stats.p95_us << ", \"p99_us\": " << warm_stats.p99_us << ", \"cache_hits\": " << warm_db_stats.cache_hits << "},\n"
     << "  \"cold_read\": {\"ops_per_sec\": " << cold_stats.ops_per_sec << ", \"p50_us\": " << cold_stats.p50_us << ", \"p95_us\": " << cold_stats.p95_us << ", \"p99_us\": " << cold_stats.p99_us << "},\n"
     << "  \"miss_bloom_on\": {\"ops_per_sec\": " << miss_bloom_stats.ops_per_sec << ", \"p50_us\": " << miss_bloom_stats.p50_us << ", \"p99_us\": " << miss_bloom_stats.p99_us << ", \"disk_reads\": " << bloom_db_stats.sstable_disk_reads << ", \"bloom_skips\": " << bloom_db_stats.bloom_skips << "},\n"
     << "  \"miss_bloom_off\": {\"ops_per_sec\": " << miss_nobloom_stats.ops_per_sec << ", \"p50_us\": " << miss_nobloom_stats.p50_us << ", \"p99_us\": " << miss_nobloom_stats.p99_us << ", \"disk_reads\": " << nobloom_db_stats.sstable_disk_reads << "},\n"
     << "  \"bloom_disk_io_saved_pct\": " << disk_io_saved_pct << ",\n"
     << "  \"bloom_speedup\": " << bloom_speedup << ",\n"
     << "  \"compaction\": {\"sstables_before\": " << before_compact.sstable_count << ", \"sstables_after\": " << after_compact.sstable_count
     << ", \"bytes_before\": " << before_compact.total_sstable_bytes << ", \"bytes_after\": " << after_compact.total_sstable_bytes
     << ", \"time_ms\": " << compact_ms << ", \"space_reclaimed_pct\": " << space_reclaimed_pct << "}\n"
     << "}\n";

  fs::remove_all(dir_bloom);
  fs::remove_all(dir_nobloom);
  return 0;
}
