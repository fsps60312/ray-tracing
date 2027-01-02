#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#ifndef __wasm__
#include <mutex>
#endif
#include <unordered_map>
#include <utility>

namespace rt {

// Thread-safe (Desktop) / single-threaded (Wasm) byte-bounded LRU cache template.
// Why: Single source of truth for bounded-RAM streaming caches (HeroStreamCache & WorldTileCache),
//      enforcing hard max_bytes_ eviction and rejecting oversized entries that exceed max_bytes_.
// Depends on: Standard library only.
// Used by: src/io/hero_loader.{h,cpp}, src/io/world_tile.{h,cpp}.
template <typename Key, typename Value, typename Hash = std::hash<Key>>
class BoundedLruCache {
public:
    explicit BoundedLruCache(size_t max_bytes, size_t min_bytes = 64u * 1024u) noexcept
        : max_bytes_(std::max(max_bytes, min_bytes)), min_bytes_(min_bytes) {}

    BoundedLruCache(const BoundedLruCache&) = delete;
    BoundedLruCache& operator=(const BoundedLruCache&) = delete;

    void set_max_bytes(size_t max_bytes, const std::function<void(const Key&, Value&)>& on_evict = {}) {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(mtx_);
#endif
        max_bytes_ = std::max(max_bytes, min_bytes_);
        evict_to_budget_locked(0u, on_evict);
    }

    [[nodiscard]] size_t max_bytes() const noexcept {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(mtx_);
#endif
        return max_bytes_;
    }

    [[nodiscard]] size_t used_bytes() const noexcept {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(mtx_);
#endif
        return used_bytes_;
    }

    [[nodiscard]] size_t count() const noexcept {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(mtx_);
#endif
        return entries_.size();
    }

    void clear(const std::function<void(const Key&, Value&)>& on_evict = {}) {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(mtx_);
#endif
        if (on_evict) {
            for (auto& kv : entries_) on_evict(kv.first, kv.second.value);
        }
        entries_.clear();
        used_bytes_ = 0u;
    }

    [[nodiscard]] bool contains(const Key& key) const {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(mtx_);
#endif
        return entries_.find(key) != entries_.end();
    }

    // Inserts or replaces `key` with `bytes` footprint. Returns false if `bytes > max_bytes_`.
    bool insert(const Key& key,
                Value&& val,
                size_t bytes,
                const std::function<void(const Key&, Value&)>& on_evict = {}) {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(mtx_);
#endif
        if (bytes > max_bytes_) {
            return false;
        }
        if (auto it = entries_.find(key); it != entries_.end()) {
            used_bytes_ = (used_bytes_ >= it->second.bytes) ? (used_bytes_ - it->second.bytes) : 0u;
            if (on_evict) on_evict(it->first, it->second.value);
            entries_.erase(it);
        }
        evict_to_budget_locked(bytes, on_evict);
        if (used_bytes_ + bytes > max_bytes_) {
            return false;
        }
        entries_.emplace(key, Entry{std::move(val), bytes, ++tick_});
        used_bytes_ += bytes;
        return true;
    }

    bool erase(const Key& key, const std::function<void(const Key&, Value&)>& on_evict = {}) {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(mtx_);
#endif
        auto it = entries_.find(key);
        if (it == entries_.end()) return false;
        used_bytes_ = (used_bytes_ >= it->second.bytes) ? (used_bytes_ - it->second.bytes) : 0u;
        if (on_evict) on_evict(it->first, it->second.value);
        entries_.erase(it);
        return true;
    }

    bool evict_lru(const std::function<void(const Key&, Value&)>& on_evict = {}) {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(mtx_);
#endif
        if (entries_.empty()) return false;
        auto victim = entries_.end();
        uint64_t best_tick = std::numeric_limits<uint64_t>::max();
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->second.last_tick < best_tick) {
                best_tick = it->second.last_tick;
                victim = it;
            }
        }
        if (victim == entries_.end()) return false;
        used_bytes_ = (used_bytes_ >= victim->second.bytes) ? (used_bytes_ - victim->second.bytes) : 0u;
        if (on_evict) on_evict(victim->first, victim->second.value);
        entries_.erase(victim);
        return true;
    }

    template <typename Fn>
    bool with_entry_touch(const Key& key, Fn&& fn) {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(mtx_);
#endif
        auto it = entries_.find(key);
        if (it == entries_.end()) return false;
        it->second.last_tick = ++tick_;
        fn(it->second.value);
        return true;
    }

    template <typename Fn>
    bool with_entry_const(const Key& key, Fn&& fn) const {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(mtx_);
#endif
        auto it = entries_.find(key);
        if (it == entries_.end()) return false;
        fn(it->second.value);
        return true;
    }

    template <typename Fn>
    void for_each_const(Fn&& fn) const {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(mtx_);
#endif
        for (const auto& kv : entries_) {
            fn(kv.first, kv.second.value);
        }
    }

private:
    struct Entry {
        Value value;
        size_t bytes = 0u;
        uint64_t last_tick = 0u;
    };

    void evict_to_budget_locked(size_t incoming_bytes,
                                const std::function<void(const Key&, Value&)>& on_evict) {
        while (!entries_.empty() && used_bytes_ + incoming_bytes > max_bytes_) {
            auto victim = entries_.end();
            uint64_t best_tick = std::numeric_limits<uint64_t>::max();
            for (auto it = entries_.begin(); it != entries_.end(); ++it) {
                if (it->second.last_tick < best_tick) {
                    best_tick = it->second.last_tick;
                    victim = it;
                }
            }
            if (victim == entries_.end()) break;
            used_bytes_ = (used_bytes_ >= victim->second.bytes) ? (used_bytes_ - victim->second.bytes) : 0u;
            if (on_evict) on_evict(victim->first, victim->second.value);
            entries_.erase(victim);
        }
    }

#ifndef __wasm__
    mutable std::mutex mtx_;
#endif
    size_t max_bytes_ = 0u;
    size_t min_bytes_ = 64u * 1024u;
    size_t used_bytes_ = 0u;
    uint64_t tick_ = 0u;
    std::unordered_map<Key, Entry, Hash> entries_;
};

} // namespace rt
