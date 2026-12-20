/*
 * File: include/ds/hash_table.hpp
 * Purpose:
 *   Concrete (NON-TEMPLATE) hash table mapping string keys to int IDs.
 *   Used in ILCDE to index normalized log templates and exact-duplicate
 *   lines efficiently (SRS FR-05, FR-06, FR-07, Section 6.1.A).
 *
 * Key Idea:
 *   1. Computes a 64-bit FNV-1a fingerprint from the input string bytes.
 *   2. Maps the hash to a power-of-two bucket index using bitwise AND.
 *   3. Resolves collisions with separate chaining (LinkedList<HashEntry>).
 *   4. Always compares BOTH the 64-bit hash and the actual key string so
 *      hash collisions can never produce false matches (SRS FR-05).
 *   5. Automatically doubles the bucket table and rehashes whenever the
 *      load factor exceeds 0.75.
 *
 * Complexity Summary:
 *   - insert / find / erase: O(1) average, O(n) worst-case (all collide)
 *   - rehash:                O(n + bucket_count)
 *   - Space:                 O(n + bucket_count)
 */

#ifndef ILCDE_DS_HASH_TABLE_HPP
#define ILCDE_DS_HASH_TABLE_HPP

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>

#include "ds/dynamic_array.hpp"
#include "ds/linked_list.hpp"

namespace ilcde {

using namespace std;

/*
 * Function: fnv1a_64
 *   Computes the standard 64-bit FNV-1a hash over an arbitrary byte buffer.
 *   Each byte is XORed into the running hash and then multiplied by the
 *   FNV prime, giving strong avalanche dispersion for log template strings.
 */
inline uint64_t fnv1a_64(const void* data, size_t len) noexcept {
    constexpr uint64_t kOffsetBasis = 14695981039346656037ULL;
    constexpr uint64_t kPrime = 1099511628211ULL;

    const unsigned char* bytes = static_cast<const unsigned char*>(data);
    uint64_t hash = kOffsetBasis;
    for (size_t i = 0; i < len; ++i) {
        hash ^= static_cast<uint64_t>(bytes[i]);
        hash *= kPrime;
    }
    return hash;
}

/* Convenience wrapper to hash a standard string with FNV-1a. */
inline uint64_t hash_string_fnv1a(const string& key) noexcept {
    return fnv1a_64(key.data(), key.size());
}

/*
 * Struct: HashEntry
 *   Stores one key-value pair inside a bucket's linked list along with its
 *   cached 64-bit hash so rehashing does not need to re-read every string.
 */
struct HashEntry {
    string key;
    int value;
    uint64_t hash;

    HashEntry() : key(), value(0), hash(0) {}
    HashEntry(const string& k, int v, uint64_t h) : key(k), value(v), hash(h) {}

    bool operator==(const HashEntry& other) const {
        return hash == other.hash && key == other.key;
    }
};

/*
 * Class: HashTable
 *   Non-templated separate-chaining hash table (string -> int).
 *   Kept concrete without template parameters to keep the codebase simple
 *   and aligned with ILCDE's template dictionary / duplicate ID use case.
 */
class HashTable {
public:
    /*
     * Constructor:
     *   Rounds 'initial_buckets' up to a power of two (minimum 16) so
     *   bucket indexing can use the fast bitmask (hash & (buckets - 1)).
     */
    explicit HashTable(size_t initial_buckets = 16)
        : buckets_(),
          size_(0),
          bucket_count_(normalize_bucket_count(initial_buckets)),
          use_forced_hash_(false),
          forced_hash_value_(0) {
        buckets_.resize(bucket_count_);
    }

    /*
     * Method: set_forced_hash_for_testing
     *   Allows unit tests to force every key to produce the same hash value
     *   so separate-chaining collision safety (SRS FR-05) can be verified
     *   directly without introducing a template Hasher parameter.
     */
    void set_forced_hash_for_testing(bool enabled, uint64_t fixed_hash = 0) noexcept {
        use_forced_hash_ = enabled;
        forced_hash_value_ = fixed_hash;
    }

    /*
     * Method: insert_or_assign
     *   Inserts (key, value) if key is not present, or overwrites the
     *   existing entry's value if key already exists.
     *   Returns true if a brand-new key was inserted, false if updated.
     */
    bool insert_or_assign(const string& key, int value) {
        /* Rehash before inserting if (size_ + 1) / bucket_count_ > 0.75. */
        if ((size_ + 1) * 4 > bucket_count_ * 3) {
            rehash(bucket_count_ * 2);
        }

        const uint64_t h = compute_hash(key);
        const size_t idx = bucket_index(h);

        /* Scan the bucket chain checking BOTH hash and full key equality. */
        LinkedList<HashEntry>::Node* curr = buckets_[idx].get_head();
        while (curr != nullptr) {
            if (curr->data.hash == h && curr->data.key == key) {
                curr->data.value = value;
                return false;
            }
            curr = curr->next;
        }

        buckets_[idx].push_back(HashEntry(key, value, h));
        ++size_;
        return true;
    }

    /*
     * Method: find (mutable & const)
     *   Returns a pointer to the stored integer value if 'key' exists,
     *   or nullptr if 'key' is not in the table.
     */
    int* find(const string& key) {
        const uint64_t h = compute_hash(key);
        const size_t idx = bucket_index(h);

        LinkedList<HashEntry>::Node* curr = buckets_[idx].get_head();
        while (curr != nullptr) {
            if (curr->data.hash == h && curr->data.key == key) {
                return &curr->data.value;
            }
            curr = curr->next;
        }
        return nullptr;
    }

    const int* find(const string& key) const {
        const uint64_t h = compute_hash(key);
        const size_t idx = bucket_index(h);

        const LinkedList<HashEntry>::Node* curr = buckets_[idx].get_head();
        while (curr != nullptr) {
            if (curr->data.hash == h && curr->data.key == key) {
                return &curr->data.value;
            }
            curr = curr->next;
        }
        return nullptr;
    }

    /* Copies the value into 'out_value' and returns true if 'key' exists. */
    bool try_get(const string& key, int& out_value) const {
        const int* ptr = find(key);
        if (ptr == nullptr) {
            return false;
        }
        out_value = *ptr;
        return true;
    }

    /* Returns true if 'key' is currently stored in the hash table. */
    bool contains(const string& key) const {
        return find(key) != nullptr;
    }

    /*
     * Method: erase
     *   Finds the matching node inside its bucket chain and removes it
     *   by calling LinkedList::remove_at(position).
     *   Returns true if the key was found and removed, false otherwise.
     */
    bool erase(const string& key) {
        const uint64_t h = compute_hash(key);
        const size_t idx = bucket_index(h);

        size_t pos = 0;
        const LinkedList<HashEntry>::Node* curr = buckets_[idx].get_head();
        while (curr != nullptr) {
            if (curr->data.hash == h && curr->data.key == key) {
                buckets_[idx].remove_at(pos);
                --size_;
                return true;
            }
            curr = curr->next;
            ++pos;
        }
        return false;
    }

    /*
     * Method: rehash
     *   Allocates a larger bucket array and redistributes every existing
     *   HashEntry using its cached 64-bit hash and the new bitmask.
     */
    void rehash(size_t new_bucket_count) {
        const size_t target = normalize_bucket_count(new_bucket_count);
        if (target <= bucket_count_) {
            return;
        }

        DynamicArray<LinkedList<HashEntry>> next_buckets;
        next_buckets.resize(target);
        const size_t mask = target - 1;

        for (size_t i = 0; i < bucket_count_; ++i) {
            const LinkedList<HashEntry>::Node* curr = buckets_[i].get_head();
            while (curr != nullptr) {
                const size_t next_idx = static_cast<size_t>(curr->data.hash) & mask;
                next_buckets[next_idx].push_back(curr->data);
                curr = curr->next;
            }
        }

        buckets_ = std::move(next_buckets);
        bucket_count_ = target;
    }

    /* Clears every bucket chain while keeping the current bucket count. */
    void clear() noexcept {
        for (size_t i = 0; i < bucket_count_; ++i) {
            buckets_[i].clear();
        }
        size_ = 0;
    }

    size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }
    size_t bucket_count() const noexcept { return bucket_count_; }

    /* Counts how many buckets currently hold at least one entry. */
    size_t non_empty_bucket_count() const noexcept {
        size_t count = 0;
        for (size_t i = 0; i < bucket_count_; ++i) {
            if (!buckets_[i].empty()) {
                ++count;
            }
        }
        return count;
    }

    /* Prints load factor and bucket distribution summary via cout. */
    void print_stats() const {
        const double load_factor =
            (bucket_count_ == 0) ? 0.0 : (static_cast<double>(size_) / bucket_count_);
        cout << "HashTable { entries=" << size_
             << ", buckets=" << bucket_count_
             << ", used_buckets=" << non_empty_bucket_count()
             << ", load_factor=" << load_factor << " }\n";
    }

private:
    /* Rounds 'requested' up to a power of two (at least 16). */
    static size_t normalize_bucket_count(size_t requested) noexcept {
        size_t power = 16;
        while (power < requested) {
            power *= 2;
        }
        return power;
    }

    /* Computes either the real FNV-1a hash or the forced test hash. */
    uint64_t compute_hash(const string& key) const noexcept {
        if (use_forced_hash_) {
            return forced_hash_value_;
        }
        return hash_string_fnv1a(key);
    }

    /* Maps a 64-bit hash to [0, bucket_count_ - 1] using bitmasking. */
    size_t bucket_index(uint64_t hash) const noexcept {
        return static_cast<size_t>(hash) & (bucket_count_ - 1);
    }

    DynamicArray<LinkedList<HashEntry>> buckets_; /* Bucket array of chains. */
    size_t size_;                                 /* Stored key-value count. */
    size_t bucket_count_;                         /* Power-of-two size.      */
    bool use_forced_hash_;                        /* Collision test toggle.  */
    uint64_t forced_hash_value_;                  /* Fixed hash for testing. */
};

}  // namespace ilcde

#endif  // ILCDE_DS_HASH_TABLE_HPP
