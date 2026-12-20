#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

#include "ds/dynamic_array.hpp"
#include "ds/hash_table.hpp"
#include "ds/linked_list.hpp"
#include "ds/merge_sort.hpp"
#include "ds/queue.hpp"
#include "ds/stack.hpp"

namespace {

int g_total_assertions = 0;
int g_failed_assertions = 0;

void check(bool condition, const char* expr, int line) {
    ++g_total_assertions;
    if (!condition) {
        ++g_failed_assertions;
        std::cerr << "  [FAIL] line " << line << ": " << expr << '\n';
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

struct NonDefault {
    int id;
    std::string tag;

    NonDefault() = delete;
    NonDefault(int i, std::string t) : id(i), tag(std::move(t)) {}
};

struct ConstantHasher {
    uint64_t operator()(const std::string&) const noexcept {
        return 0xCAFEBABEULL;
    }
};

struct SortRecord {
    int key;
    size_t original_index;

    SortRecord() : key(0), original_index(0) {}
    SortRecord(int k, size_t idx) : key(k), original_index(idx) {}
};

template <typename Fn>
bool run_suite(const char* name, Fn fn) {
    const int before_asserts = g_total_assertions;
    const int before_fails = g_failed_assertions;
    const auto start = std::chrono::steady_clock::now();
    try {
        fn();
    } catch (const std::exception& ex) {
        ++g_total_assertions;
        ++g_failed_assertions;
        std::cerr << "  [EXCEPTION] " << name << ": " << ex.what() << '\n';
    }
    const auto end = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(end - start).count();
    const int ran = g_total_assertions - before_asserts;
    const int fails = g_failed_assertions - before_fails;
    std::cout << (fails == 0 ? "[PASS] " : "[FAIL] ") << name
              << " (" << (ran - fails) << "/" << ran << " assertions, "
              << ms << " ms)\n";
    return fails == 0;
}

void test_dynamic_array() {
    ilcde::ds::DynamicArray<int> arr;
    CHECK(arr.empty());
    CHECK(arr.size() == 0);

    for (int i = 0; i < 10000; ++i) {
        arr.push_back(i * 3);
    }
    CHECK(arr.size() == 10000);
    CHECK(arr.capacity() >= 10000);
    CHECK(arr.front() == 0);
    CHECK(arr.back() == 9999 * 3);
    CHECK(arr[5432] == 5432 * 3);
    CHECK(arr.at(1234) == 1234 * 3);

    bool threw = false;
    try {
        (void)arr.at(10000);
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);

    // Copy constructor & self-assignment
    ilcde::ds::DynamicArray<int> copy(arr);
    CHECK(copy.size() == arr.size());
    copy[0] = -42;
    CHECK(arr[0] == 0);
    CHECK(copy[0] == -42);

    // Guarded self-assignment (via indirection to avoid -Wself-assign-overloaded)
    ilcde::ds::DynamicArray<int>* copy_ptr = &copy;
    copy = *copy_ptr;
    CHECK(copy.size() == 10000);
    CHECK(copy[0] == -42);

    // Move constructor & move assignment
    ilcde::ds::DynamicArray<int> moved(std::move(copy));
    CHECK(moved.size() == 10000);
    CHECK(moved[0] == -42);
    CHECK(copy.empty());

    moved.pop_back();
    CHECK(moved.size() == 9999);
    moved.resize(100);
    CHECK(moved.size() == 100);
    moved.resize(120, 77);
    CHECK(moved.size() == 120);
    CHECK(moved[119] == 77);
    moved.clear();
    CHECK(moved.empty());

    // Non-default-constructible type with reserve + emplace_back
    ilcde::ds::DynamicArray<NonDefault> nd;
    nd.reserve(32);
    CHECK(nd.capacity() == 32);
    for (int i = 0; i < 64; ++i) {
        nd.emplace_back(i, "item_" + std::to_string(i));
    }
    CHECK(nd.size() == 64);
    CHECK(nd[63].id == 63);
    CHECK(nd[63].tag == "item_63");

    // Fill constructor
    ilcde::ds::DynamicArray<std::string> filled(5, "ok");
    CHECK(filled.size() == 5);
    CHECK(filled[4] == "ok");
}

void test_linked_list() {
    ilcde::ds::LinkedList<int> list;
    CHECK(list.empty());

    list.push_back(2);
    list.push_front(1);
    list.push_back(3);
    list.push_back(4);
    list.push_front(0);
    CHECK(list.size() == 5);

    int expected = 0;
    for (int v : list) {
        CHECK(v == expected);
        ++expected;
    }

    int* found = list.find_if([](int v) { return v == 3; });
    CHECK(found != nullptr && *found == 3);
    const ilcde::ds::LinkedList<int>& clist = list;
    const int* not_found = clist.find_if([](int v) { return v == 99; });
    CHECK(not_found == nullptr);

    // Const iterator conversion from Iterator
    ilcde::ds::LinkedList<int>::ConstIterator cit = list.begin();
    CHECK(*cit == 0);

    // Remove head, middle, tail
    CHECK(list.remove_first([](int v) { return v == 0; }));
    CHECK(list.remove_first([](int v) { return v == 2; }));
    CHECK(list.remove_first([](int v) { return v == 4; }));
    CHECK(!list.remove_first([](int v) { return v == 4; }));
    CHECK(list.size() == 2);

    int rem[2] = {};
    size_t idx = 0;
    for (const int& v : clist) {
        rem[idx++] = v;
    }
    CHECK(rem[0] == 1 && rem[1] == 3);

    // Push after tail removal verifies tail_ updated properly
    list.push_back(5);
    CHECK(list.size() == 3);

    // Deep copy and self-assignment
    ilcde::ds::LinkedList<int> copy(list);
    CHECK(copy.size() == 3);
    int* cptr = copy.find_if([](int v) { return v == 1; });
    CHECK(cptr != nullptr);
    *cptr = 100;
    CHECK(list.find_if([](int v) { return v == 1; }) != nullptr);

    ilcde::ds::LinkedList<int>* self_ptr = &copy;
    copy = *self_ptr;
    CHECK(copy.size() == 3);

    ilcde::ds::LinkedList<int> moved(std::move(copy));
    CHECK(moved.size() == 3);
    CHECK(copy.empty());

    moved.clear();
    CHECK(moved.empty());
}

void test_hash_table() {
    // Official 64-bit FNV-1a test vectors
    const std::string empty_str;
    const std::string foobar = "foobar";
    CHECK(ilcde::ds::fnv1a_64(empty_str.data(), empty_str.size()) == 14695981039346656037ULL);
    CHECK(ilcde::ds::fnv1a_64(foobar.data(), foobar.size()) == 0x85944171f73967e8ULL);

    // 5,000 insertions forcing multiple rehashes
    ilcde::ds::HashTable<std::string, int> table;
    CHECK(table.empty());
    for (int i = 0; i < 5000; ++i) {
        const bool inserted = table.insert_or_assign("tpl_" + std::to_string(i), i);
        CHECK(inserted);
    }
    CHECK(table.size() == 5000);
    CHECK(table.bucket_count() >= 8192);
    CHECK(table.non_empty_bucket_count() > 1000);

    for (int i = 0; i < 5000; ++i) {
        const int* val = table.find("tpl_" + std::to_string(i));
        CHECK(val != nullptr && *val == i);
    }

    // Update existing key via insert_or_assign
    CHECK(!table.insert_or_assign("tpl_42", 9999));
    CHECK(*table.find("tpl_42") == 9999);
    CHECK(table.size() == 5000);

    // try_emplace on existing vs new key
    auto res_existing = table.try_emplace("tpl_42", -1);
    CHECK(!res_existing.second && *res_existing.first == 9999);
    auto res_new = table.try_emplace("tpl_new", 777);
    CHECK(res_new.second && *res_new.first == 777);
    CHECK(table.size() == 5001);

    // Erase
    CHECK(table.erase("tpl_100"));
    CHECK(!table.erase("tpl_100"));
    CHECK(!table.contains("tpl_100"));
    CHECK(table.size() == 5000);

    // Verify for_each visits all entries
    size_t visited = 0;
    table.for_each([&](const std::string&, int&) { ++visited; });
    CHECK(visited == 5000);

    // Forced hash collision test (FR-05): all 64 distinct keys share hash 0xCAFEBABE
    ilcde::ds::HashTable<std::string, int, ConstantHasher> collide_table;
    for (int i = 0; i < 64; ++i) {
        CHECK(collide_table.insert_or_assign("collision_key_" + std::to_string(i), i * 10));
    }
    CHECK(collide_table.size() == 64);
    CHECK(collide_table.non_empty_bucket_count() == 1);

    for (int i = 0; i < 64; ++i) {
        const int* val = collide_table.find("collision_key_" + std::to_string(i));
        CHECK(val != nullptr && *val == i * 10);
    }
    CHECK(!collide_table.contains("collision_key_64"));
    CHECK(!collide_table.insert_or_assign("collision_key_17", 1717));
    CHECK(*collide_table.find("collision_key_17") == 1717);
    CHECK(collide_table.erase("collision_key_0"));
    CHECK(collide_table.erase("collision_key_31"));
    CHECK(collide_table.erase("collision_key_63"));
    CHECK(collide_table.size() == 61);
    for (int i = 1; i < 63; ++i) {
        if (i == 31) {
            CHECK(!collide_table.contains("collision_key_31"));
        } else {
            const int expected_val = (i == 17) ? 1717 : (i * 10);
            const int* val = collide_table.find("collision_key_" + std::to_string(i));
            CHECK(val != nullptr && *val == expected_val);
        }
    }

    collide_table.clear();
    CHECK(collide_table.empty());
}

void test_queue() {
    ilcde::ds::Queue<int> q;
    CHECK(q.empty());

    // Circular wrap-around stress test: push 6, pop 4 repeatedly 1,000 times
    int next_push = 0;
    int next_pop = 0;
    for (int round = 0; round < 1000; ++round) {
        for (int i = 0; i < 6; ++i) {
            q.enqueue(next_push++);
        }
        for (int i = 0; i < 4; ++i) {
            CHECK(q.front() == next_pop);
            CHECK(q.dequeue() == next_pop);
            ++next_pop;
        }
    }
    CHECK(q.size() == 2000);

    // Push up to 5,000 total items in queue
    while (q.size() < 5000) {
        q.enqueue(next_push++);
    }
    CHECK(q.size() == 5000);

    // Copy & move verification
    ilcde::ds::Queue<int> copy(q);
    CHECK(copy.size() == 5000);
    ilcde::ds::Queue<int> moved(std::move(copy));
    CHECK(moved.size() == 5000);
    CHECK(copy.empty());

    while (!moved.empty()) {
        CHECK(moved.dequeue() == next_pop++);
    }
    CHECK(moved.empty());
    CHECK(q.size() == 5000);
    q.clear();
    CHECK(q.empty());
}

void test_stack() {
    ilcde::ds::Stack<int> st;
    CHECK(st.empty());
    for (int i = 0; i < 2000; ++i) {
        st.push(i);
    }
    CHECK(st.size() == 2000);
    for (int i = 1999; i >= 0; --i) {
        CHECK(st.top() == i);
        CHECK(st.pop_value() == i);
    }
    CHECK(st.empty());

    bool threw = false;
    try {
        st.pop();
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);
}

void test_merge_sort() {
    // Empty
    ilcde::ds::DynamicArray<int> empty_arr;
    ilcde::ds::merge_sort(empty_arr);
    CHECK(empty_arr.empty());

    // Single element
    ilcde::ds::DynamicArray<int> single;
    single.push_back(42);
    ilcde::ds::merge_sort(single);
    CHECK(single.size() == 1 && single[0] == 42);

    // Reverse sorted
    ilcde::ds::DynamicArray<int> rev;
    for (int i = 500; i >= 0; --i) {
        rev.push_back(i);
    }
    ilcde::ds::merge_sort(rev);
    for (size_t i = 0; i < rev.size(); ++i) {
        CHECK(rev[i] == static_cast<int>(i));
    }

    // 10,000 deterministic pseudo-random records + stability check
    ilcde::ds::DynamicArray<SortRecord> records;
    records.reserve(10000);
    uint64_t rng = 0x123456789ABCDEF0ULL;
    for (size_t i = 0; i < 10000; ++i) {
        rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
        const int key = static_cast<int>((rng >> 32) % 250);  // heavy duplicate keys
        records.emplace_back(key, i);
    }

    ilcde::ds::merge_sort(records, [](const SortRecord& a, const SortRecord& b) {
        return a.key < b.key;
    });

    for (size_t i = 1; i < records.size(); ++i) {
        CHECK(records[i - 1].key <= records[i].key);
        if (records[i - 1].key == records[i].key) {
            CHECK(records[i - 1].original_index < records[i].original_index);
        }
    }
}

}  // namespace

int main() {
    std::cout << "=== ILCDE Phase 1 Custom DSA Unit Test Suite ===\n";
    bool all_ok = true;
    all_ok &= run_suite("DynamicArray", test_dynamic_array);
    all_ok &= run_suite("LinkedList", test_linked_list);
    all_ok &= run_suite("HashTable (FNV-1a + Forced Collisions)", test_hash_table);
    all_ok &= run_suite("Queue (Circular Buffer Wrap-Around)", test_queue);
    all_ok &= run_suite("Stack", test_stack);
    all_ok &= run_suite("MergeSort (10k + Stability)", test_merge_sort);

    std::cout << "------------------------------------------------\n"
              << "Total assertions: " << g_total_assertions
              << ", Failed: " << g_failed_assertions << '\n';
    return all_ok ? 0 : 1;
}
