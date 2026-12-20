/*
 * File: include/ds/stack.hpp
 * Purpose:
 *   Custom LIFO (Last-In, First-Out) stack built on top of DynamicArray.
 *   Used for reversal, parsing, and decoding helpers (SRS Section 6.1.E).
 *
 * Key Idea:
 *   Reuses our custom DynamicArray<T> so push/pop happen at the back of
 *   the contiguous array with zero duplicate memory management code.
 *
 * Complexity Summary:
 *   - push:  O(1) amortized
 *   - pop:   O(1)
 *   - top:   O(1)
 *   - Space: O(n)
 */

#ifndef ILCDE_DS_STACK_HPP
#define ILCDE_DS_STACK_HPP

#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <utility>

#include "ds/dynamic_array.hpp"

namespace ilcde {

using namespace std;

/*
 * Class: Stack<T>
 *   Simple array-backed stack providing standard push, pop, pop_value,
 *   top, and cout print operations.
 */
template <typename T>
class Stack {
public:
    Stack() noexcept = default;

    /* Pushes a copy of 'value' onto the top of the stack. */
    void push(const T& value) {
        data_.push_back(value);
    }

    /*
     * Method: pop_value
     *   Removes and returns the top element.
     *   Throws out_of_range if the stack is empty.
     */
    T pop_value() {
        if (data_.empty()) {
            throw out_of_range("Stack::pop_value on empty stack");
        }
        T result = std::move(data_.back());
        data_.pop_back();
        return result;
    }

    /* Removes the top element without returning it. */
    void pop() {
        if (data_.empty()) {
            throw out_of_range("Stack::pop on empty stack");
        }
        data_.pop_back();
    }

    /* Returns a reference to the top element without removing it. */
    T& top() {
        if (data_.empty()) {
            throw out_of_range("Stack::top on empty stack");
        }
        return data_.back();
    }

    const T& top() const {
        if (data_.empty()) {
            throw out_of_range("Stack::top on empty stack");
        }
        return data_.back();
    }

    size_t size() const noexcept { return data_.size(); }
    bool empty() const noexcept { return data_.empty(); }
    void clear() noexcept { data_.clear(); }

    /* Prints stack elements from top down to bottom via cout. */
    void print(size_t max_items = 10) const {
        cout << "top [";
        const size_t total = data_.size();
        const size_t limit = (total < max_items) ? total : max_items;
        for (size_t i = 0; i < limit; ++i) {
            cout << data_[total - 1 - i];
            if (i + 1 < limit) {
                cout << ", ";
            }
        }
        if (total > max_items) {
            cout << ", ... (" << total << " total)";
        }
        cout << "] bottom\n";
    }

private:
    DynamicArray<T> data_; /* Backing contiguous storage. */
};

}  // namespace ilcde

#endif  // ILCDE_DS_STACK_HPP
