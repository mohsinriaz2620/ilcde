/*
 * File: tests/test_ds.cpp
 * Purpose:
 *   Unit test suite verifying all six Phase 1 custom data structures:
 *   DynamicArray, LinkedList, HashTable (non-template), Queue, Stack,
 *   and merge_sort.
 *
 * Key Checks:
 *   - Bounds checking, resizing, copy/move, and self-assignment guards
 *   - Direct Node* traversal and head/middle/tail removal on LinkedList
 *   - FNV-1a official test vectors and forced hash collision test (FR-05)
 *   - Circular buffer wrap-around stress test on Queue
 *   - LIFO ordering and underflow check on Stack
 *   - 10,000-element sorting and strict stability check on merge_sort
 *
 * Note:
 *   Written with ZERO templates (uses a plain TestFunc function pointer)
 *   per the project coding style rules in AGENTS.md.
 */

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

using namespace std;
using namespace ilcde;

namespace {

int g_total_assertions = 0;
int g_failed_assertions = 0;

/*
 * Function: check
 *   Records a single test assertion result and prints the failing line
 *   and expression to cerr if the condition evaluates to false.
 */
void check(bool condition, const char* expr, int line) {
    ++g_total_assertions;
    if (!condition) {
        ++g_failed_assertions;
        cerr << "  [FAIL] line " << line << ": " << expr << '\n';
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

/*
 * Struct: SortRecord
 *   Helper record used to verify merge_sort stability.
 *   operator< compares only 'key' so records with equal keys must preserve
 *   their original_index order after sorting.
 */
struct SortRecord {
    int key;
    size_t original_index;

    SortRecord() : key(0), original_index(0) {}
    SortRecord(int k, size_t idx) : key(k), original_index(idx) {}

    bool operator<(const SortRecord& other) const {
        return key < other.key;
    }
};

/* Concrete function pointer type (no template helper needed). */
using TestFunc = void (*)();

/*
 * Function: run_suite
 *   Executes one named test suite function, catches unexpected exceptions,
 *   measures runtime in milliseconds, and prints a concise summary row.
 */
bool run_suite(const char* name, TestFunc fn) {
    const int before_asserts = g_total_assertions;
    const int before_fails = g_failed_assertions;
    const auto start = chrono::steady_clock::now();

    try {
        fn();
    } catch (const exception& ex) {
        ++g_total_assertions;
        ++g_failed_assertions;
        cerr << "  [EXCEPTION] " << name << ": " << ex.what() << '\n';
    }

    const auto end = chrono::steady_clock::now();
    const double ms = chrono::duration<double, milli>(end - start).count();
    const int ran = g_total_assertions - before_asserts;
    const int fails = g_failed_assertions - before_fails;

    cout << (fails == 0 ? "[PASS] " : "[FAIL] ") << name
         << " (" << (ran - fails) << "/" << ran << " assertions, "
         << ms << " ms)\n";
    return fails == 0;
}

/*
 * Test Suite: test_dynamic_array
 *   Tests growth across 10,000 pushes, bounds-checked access, deep copy,
 *   guarded self-assignment, move semantics, pop_back, resize, and clear.
 */
void test_dynamic_array() {
    DynamicArray<int> arr;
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
    } catch (const out_of_range&) {
        threw = true;
    }
    CHECK(threw);

    /* Verify deep copy leaves original untouched. */
    DynamicArray<int> copy(arr);
    CHECK(copy.size() == arr.size());
    copy[0] = -42;
    CHECK(arr[0] == 0);
    CHECK(copy[0] == -42);

    /* Verify self-assignment guard via pointer indirection. */
    DynamicArray<int>* copy_ptr = &copy;
    copy = *copy_ptr;
    CHECK(copy.size() == 10000);
    CHECK(copy[0] == -42);

    /* Verify move constructor transfers ownership cleanly. */
    DynamicArray<int> moved(std::move(copy));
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

    DynamicArray<string> filled(5, "ok");
    CHECK(filled.size() == 5);
    CHECK(filled[4] == "ok");
}

/*
 * Test Suite: test_linked_list
 *   Tests push_front/push_back, textbook Node* traversal, contains,
 *   remove_value and remove_at (head, middle, tail), tail integrity after
 *   deletion, deep copy, self-assignment, move semantics, and clear.
 */
void test_linked_list() {
    LinkedList<int> list;
    CHECK(list.empty());

    list.push_back(2);
    list.push_front(1);
    list.push_back(3);
    list.push_back(4);
    list.push_front(0);
    CHECK(list.size() == 5);

    /* Direct Node* traversal: should visit 0, 1, 2, 3, 4. */
    int expected = 0;
    const LinkedList<int>::Node* curr = list.get_head();
    while (curr != nullptr) {
        CHECK(curr->data == expected);
        ++expected;
        curr = curr->next;
    }

    CHECK(list.contains(3));
    CHECK(!list.contains(99));

    /* Remove head (0), middle (2), and tail (4). */
    CHECK(list.remove_at(0));       /* removes 0 -> [1, 2, 3, 4] */
    CHECK(list.remove_value(2));    /* removes 2 -> [1, 3, 4]    */
    CHECK(list.remove_value(4));    /* removes 4 -> [1, 3]       */
    CHECK(!list.remove_value(4));
    CHECK(!list.remove_at(10));
    CHECK(list.size() == 2);

    /* Pushing after removing tail verifies tail_ pointer stayed valid. */
    list.push_back(5);
    CHECK(list.size() == 3);
    CHECK(list.contains(5));

    int expected_after[3] = {1, 3, 5};
    size_t idx = 0;
    curr = list.get_head();
    while (curr != nullptr) {
        CHECK(curr->data == expected_after[idx]);
        ++idx;
        curr = curr->next;
    }

    /* Deep copy check: editing copy must not change original. */
    LinkedList<int> copy(list);
    CHECK(copy.size() == 3);
    copy.get_head()->data = 100;
    CHECK(list.contains(1));
    CHECK(!copy.contains(1));

    LinkedList<int>* self_ptr = &copy;
    copy = *self_ptr;
    CHECK(copy.size() == 3);

    LinkedList<int> moved(std::move(copy));
    CHECK(moved.size() == 3);
    CHECK(copy.empty());

    moved.clear();
    CHECK(moved.empty());
}

/*
 * Test Suite: test_hash_table
 *   Verifies official 64-bit FNV-1a vectors, 5,000 insertions across
 *   multiple rehashes, find/try_get/erase, and forced hash collisions
 *   (64 distinct keys mapped into a single bucket) per SRS FR-05.
 */
void test_hash_table() {
    const string empty_str;
    const string foobar = "foobar";
    CHECK(fnv1a_64(empty_str.data(), empty_str.size()) == 14695981039346656037ULL);
    CHECK(fnv1a_64(foobar.data(), foobar.size()) == 0x85944171f73967e8ULL);

    HashTable table;
    CHECK(table.empty());

    /* Insert 5,000 keys to trigger repeated table doublings and rehashes. */
    for (int i = 0; i < 5000; ++i) {
        CHECK(table.insert_or_assign("tpl_" + to_string(i), i));
    }
    CHECK(table.size() == 5000);
    CHECK(table.bucket_count() >= 8192);
    CHECK(table.non_empty_bucket_count() > 1000);

    for (int i = 0; i < 5000; ++i) {
        const int* val = table.find("tpl_" + to_string(i));
        CHECK(val != nullptr && *val == i);
    }

    /* Update existing key and verify try_get. */
    CHECK(!table.insert_or_assign("tpl_42", 9999));
    int out_val = -1;
    CHECK(table.try_get("tpl_42", out_val) && out_val == 9999);
    CHECK(!table.try_get("does_not_exist", out_val));
    CHECK(table.size() == 5000);

    /* Erase check. */
    CHECK(table.erase("tpl_100"));
    CHECK(!table.erase("tpl_100"));
    CHECK(!table.contains("tpl_100"));
    CHECK(table.size() == 4999);

    /*
     * Forced Collision Test (SRS FR-05):
     *   Force all 64 distinct keys to produce the exact same hash 0xCAFEBABE.
     *   Every entry lands in a single bucket chain, proving lookups, updates,
     *   and deletions compare the actual key string and never collide wrongly.
     */
    HashTable collide_table;
    collide_table.set_forced_hash_for_testing(true, 0xCAFEBABEULL);

    for (int i = 0; i < 64; ++i) {
        CHECK(collide_table.insert_or_assign("collision_key_" + to_string(i), i * 10));
    }
    CHECK(collide_table.size() == 64);
    CHECK(collide_table.non_empty_bucket_count() == 1);

    for (int i = 0; i < 64; ++i) {
        const int* val = collide_table.find("collision_key_" + to_string(i));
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
            const int* val = collide_table.find("collision_key_" + to_string(i));
            CHECK(val != nullptr && *val == expected_val);
        }
    }

    collide_table.clear();
    CHECK(collide_table.empty());
}

/*
 * Test Suite: test_queue
 *   Stress-tests circular wrap-around by pushing 6 and popping 4 across
 *   1,000 rounds, then growing to 5,000 queued items and verifying copy/move.
 */
void test_queue() {
    Queue<int> q;
    CHECK(q.empty());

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

    while (q.size() < 5000) {
        q.enqueue(next_push++);
    }
    CHECK(q.size() == 5000);

    Queue<int> copy(q);
    CHECK(copy.size() == 5000);
    Queue<int> moved(std::move(copy));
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

/*
 * Test Suite: test_stack
 *   Verifies strict LIFO ordering across 2,000 pushes/pops and confirms
 *   popping an empty stack throws out_of_range.
 */
void test_stack() {
    Stack<int> st;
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
    } catch (const out_of_range&) {
        threw = true;
    }
    CHECK(threw);
}

/*
 * Test Suite: test_merge_sort
 *   Tests empty, single-element, reverse-sorted, and 10,000 deterministic
 *   pseudo-random SortRecord items with heavy duplicate keys to prove
 *   both sorted ordering and strict stability.
 */
void test_merge_sort() {
    DynamicArray<int> empty_arr;
    merge_sort(empty_arr);
    CHECK(empty_arr.empty());

    DynamicArray<int> single;
    single.push_back(42);
    merge_sort(single);
    CHECK(single.size() == 1 && single[0] == 42);

    DynamicArray<int> rev;
    for (int i = 500; i >= 0; --i) {
        rev.push_back(i);
    }
    merge_sort(rev);
    for (size_t i = 0; i < rev.size(); ++i) {
        CHECK(rev[i] == static_cast<int>(i));
    }

    DynamicArray<SortRecord> records;
    records.reserve(10000);
    uint64_t rng = 0x123456789ABCDEF0ULL;
    for (size_t i = 0; i < 10000; ++i) {
        rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
        const int key = static_cast<int>((rng >> 32) % 250);
        records.push_back(SortRecord(key, i));
    }

    merge_sort(records);

    for (size_t i = 1; i < records.size(); ++i) {
        CHECK(records[i - 1].key <= records[i].key);
        if (records[i - 1].key == records[i].key) {
            CHECK(records[i - 1].original_index < records[i].original_index);
        }
    }
}

}  // namespace

/*
 * Function: main
 *   Runs all six Phase 1 custom DSA test suites and returns 0 only if
 *   every assertion passes.
 */
int main() {
    cout << "=== ILCDE Phase 1 Custom DSA Unit Test Suite ===\n";
    bool all_ok = true;
    all_ok &= run_suite("DynamicArray", test_dynamic_array);
    all_ok &= run_suite("LinkedList", test_linked_list);
    all_ok &= run_suite("HashTable (Non-Template, FNV-1a + Collisions)", test_hash_table);
    all_ok &= run_suite("Queue (Circular Buffer Wrap-Around)", test_queue);
    all_ok &= run_suite("Stack", test_stack);
    all_ok &= run_suite("MergeSort (10k + Stability)", test_merge_sort);

    cout << "------------------------------------------------\n"
         << "Total assertions: " << g_total_assertions
         << ", Failed: " << g_failed_assertions << '\n';
    return all_ok ? 0 : 1;
}
