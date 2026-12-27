#pragma once

#include <cstddef>
#include <cstdint>
#include <list>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>

namespace lsm {

// Thread-safe O(1) Least-Recently-Used Cache.
template <typename K, typename V>
class LRUCache {
 public:
  explicit LRUCache(size_t capacity) : capacity_(capacity) {}

  std::optional<V> Get(const K& key) {
    std::lock_guard<std::mutex> lock(mu_);
    if (capacity_ == 0) {
      ++misses_;
      return std::nullopt;
    }
    auto it = map_.find(key);
    if (it == map_.end()) {
      ++misses_;
      return std::nullopt;
    }
    ++hits_;
    items_.splice(items_.begin(), items_, it->second);
    return it->second->second;
  }

  void Put(const K& key, const V& value) {
    std::lock_guard<std::mutex> lock(mu_);
    if (capacity_ == 0) return;
    auto it = map_.find(key);
    if (it != map_.end()) {
      it->second->second = value;
      items_.splice(items_.begin(), items_, it->second);
      return;
    }
    if (items_.size() >= capacity_) {
      auto last = items_.end();
      --last;
      map_.erase(last->first);
      items_.pop_back();
      ++evictions_;
    }
    items_.emplace_front(key, value);
    map_[key] = items_.begin();
  }

  void Erase(const K& key) {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = map_.find(key);
    if (it != map_.end()) {
      items_.erase(it->second);
      map_.erase(it);
    }
  }

  void Clear() {
    std::lock_guard<std::mutex> lock(mu_);
    items_.clear();
    map_.clear();
  }

  size_t Size() const {
    std::lock_guard<std::mutex> lock(mu_);
    return items_.size();
  }

  uint64_t Hits() const {
    std::lock_guard<std::mutex> lock(mu_);
    return hits_;
  }

  uint64_t Misses() const {
    std::lock_guard<std::mutex> lock(mu_);
    return misses_;
  }

  uint64_t Evictions() const {
    std::lock_guard<std::mutex> lock(mu_);
    return evictions_;
  }

  void ResetCounters() {
    std::lock_guard<std::mutex> lock(mu_);
    hits_ = 0;
    misses_ = 0;
    evictions_ = 0;
  }

 private:
  size_t capacity_;
  mutable std::mutex mu_;
  std::list<std::pair<K, V>> items_;
  std::unordered_map<K, typename std::list<std::pair<K, V>>::iterator> map_;
  uint64_t hits_ = 0;
  uint64_t misses_ = 0;
  uint64_t evictions_ = 0;
};

}  // namespace lsm
