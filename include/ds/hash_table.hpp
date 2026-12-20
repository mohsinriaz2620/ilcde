#ifndef ILCDE_DS_HASH_TABLE_HPP
#define ILCDE_DS_HASH_TABLE_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "ds/dynamic_array.hpp"
#include "ds/linked_list.hpp"

namespace ilcde::ds {

inline uint64_t fnv1a_64(const void* data, size_t len) noexcept {
    constexpr uint64_t kOffsetBasis = 14695981039346656037ULL;
    constexpr uint64_t kPrime = 1099511628211ULL;

    const auto* bytes = static_cast<const uint8_t*>(data);
    uint64_t hash = kOffsetBasis;
    for (size_t i = 0; i < len; ++i) {
        hash ^= static_cast<uint64_t>(bytes[i]);
        hash *= kPrime;
    }
    return hash;
}

struct FNV1aHasher {
    uint64_t operator()(const std::string& key) const noexcept {
        return fnv1a_64(key.data(), key.size());
    }

    uint64_t operator()(std::string_view key) const noexcept {
        return fnv1a_64(key.data(), key.size());
    }

    uint64_t operator()(uint64_t key) const noexcept {
        return fnv1a_64(&key, sizeof(key));
    }

    uint64_t operator()(uint32_t key) const noexcept {
        return fnv1a_64(&key, sizeof(key));
    }

    uint64_t operator()(int key) const noexcept {
        return fnv1a_64(&key, sizeof(key));
    }
};

template <typename K>
struct DefaultKeyEqual {
    bool operator()(const K& a, const K& b) const {
        return a == b;
    }
};

template <typename K, typename V, typename Hasher = FNV1aHasher,
          typename KeyEqual = DefaultKeyEqual<K>>
class HashTable {
private:
    struct Entry {
        K key;
        V value;
        uint64_t hash;

        Entry(K k, V v, uint64_t h)
            : key(std::move(k)), value(std::move(v)), hash(h) {}
    };

public:
    explicit HashTable(size_t initial_buckets = 16)
        : buckets_(), size_(0), bucket_count_(normalize_bucket_count(initial_buckets)),
          hasher_(), key_eq_() {
        buckets_.resize(bucket_count_);
    }

    bool insert_or_assign(const K& key, V value) {
        ensure_load_factor();
        const uint64_t h = hasher_(key);
        const size_t idx = bucket_index(h);
        Entry* existing = buckets_[idx].find_if([&](const Entry& e) {
            return e.hash == h && key_eq_(e.key, key);
        });
        if (existing != nullptr) {
            existing->value = std::move(value);
            return false;
        }
        buckets_[idx].emplace_back(key, std::move(value), h);
        ++size_;
        return true;
    }

    std::pair<V*, bool> try_emplace(const K& key, V default_value) {
        ensure_load_factor();
        const uint64_t h = hasher_(key);
        const size_t idx = bucket_index(h);
        Entry* existing = buckets_[idx].find_if([&](const Entry& e) {
            return e.hash == h && key_eq_(e.key, key);
        });
        if (existing != nullptr) {
            return {&existing->value, false};
        }
        Entry& inserted = buckets_[idx].emplace_back(key, std::move(default_value), h);
        ++size_;
        return {&inserted.value, true};
    }

    V* find(const K& key) {
        const uint64_t h = hasher_(key);
        const size_t idx = bucket_index(h);
        Entry* existing = buckets_[idx].find_if([&](const Entry& e) {
            return e.hash == h && key_eq_(e.key, key);
        });
        return existing ? &existing->value : nullptr;
    }

    const V* find(const K& key) const {
        const uint64_t h = hasher_(key);
        const size_t idx = bucket_index(h);
        const Entry* existing = buckets_[idx].find_if([&](const Entry& e) {
            return e.hash == h && key_eq_(e.key, key);
        });
        return existing ? &existing->value : nullptr;
    }

    bool contains(const K& key) const {
        return find(key) != nullptr;
    }

    bool erase(const K& key) {
        const uint64_t h = hasher_(key);
        const size_t idx = bucket_index(h);
        const bool removed = buckets_[idx].remove_first([&](const Entry& e) {
            return e.hash == h && key_eq_(e.key, key);
        });
        if (removed) {
            --size_;
        }
        return removed;
    }

    void clear() noexcept {
        for (size_t i = 0; i < bucket_count_; ++i) {
            buckets_[i].clear();
        }
        size_ = 0;
    }

    void rehash(size_t new_bucket_count) {
        const size_t target = normalize_bucket_count(new_bucket_count);
        if (target <= bucket_count_) {
            return;
        }
        DynamicArray<LinkedList<Entry>> next_buckets;
        next_buckets.resize(target);
        const size_t mask = target - 1;
        for (size_t i = 0; i < bucket_count_; ++i) {
            for (auto& entry : buckets_[i]) {
                const size_t next_idx = static_cast<size_t>(entry.hash) & mask;
                next_buckets[next_idx].emplace_back(
                    std::move(entry.key), std::move(entry.value), entry.hash);
            }
        }
        buckets_ = std::move(next_buckets);
        bucket_count_ = target;
    }

    size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }
    size_t bucket_count() const noexcept { return bucket_count_; }

    size_t non_empty_bucket_count() const noexcept {
        size_t count = 0;
        for (size_t i = 0; i < bucket_count_; ++i) {
            if (!buckets_[i].empty()) {
                ++count;
            }
        }
        return count;
    }

    template <typename Func>
    void for_each(Func&& fn) {
        for (size_t i = 0; i < bucket_count_; ++i) {
            for (auto& entry : buckets_[i]) {
                fn(static_cast<const K&>(entry.key), entry.value);
            }
        }
    }

    template <typename Func>
    void for_each(Func&& fn) const {
        for (size_t i = 0; i < bucket_count_; ++i) {
            for (const auto& entry : buckets_[i]) {
                fn(entry.key, entry.value);
            }
        }
    }

private:
    static size_t normalize_bucket_count(size_t requested) noexcept {
        size_t power = 16;
        while (power < requested) {
            power *= 2;
        }
        return power;
    }

    size_t bucket_index(uint64_t hash) const noexcept {
        return static_cast<size_t>(hash) & (bucket_count_ - 1);
    }

    void ensure_load_factor() {
        // Rehash when (size_ + 1) / bucket_count_ > 0.75 => (size_ + 1) * 4 > bucket_count_ * 3
        if ((size_ + 1) * 4 > bucket_count_ * 3) {
            rehash(bucket_count_ * 2);
        }
    }

    DynamicArray<LinkedList<Entry>> buckets_;
    size_t size_;
    size_t bucket_count_;
    Hasher hasher_;
    KeyEqual key_eq_;
};

}  // namespace ilcde::ds

#endif  // ILCDE_DS_HASH_TABLE_HPP
