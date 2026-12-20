/*
 * File: include/ds/dynamic_array.hpp
 * Purpose:
 *   Custom resizable contiguous array implementation for ILCDE.
 *   Replaces std::vector to satisfy SRS Section 2.5 Constraint #2
 *   and Section 6.1.C (Arrays and Strings).
 *
 * Key Idea:
 *   Stores elements in a heap-allocated array created with standard
 *   new T[capacity] and released with delete[]. When the array is full,
 *   capacity doubles (starting from 8) so repeated push_back operations
 *   run in amortized O(1) time.
 *
 * Complexity Summary:
 *   - Access by index: O(1)
 *   - push_back:       O(1) amortized, O(n) on resize
 *   - pop_back:        O(1)
 *   - Space:           O(capacity)
 */

#ifndef ILCDE_DS_DYNAMIC_ARRAY_HPP
#define ILCDE_DS_DYNAMIC_ARRAY_HPP

#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace ilcde {

using namespace std;

/*
 * Class: DynamicArray<T>
 *   Generic contiguous dynamic array using a single template parameter T.
 *   Assumes T is default-constructible so standard new T[] / delete[]
 *   memory management can be used cleanly without placement new.
 */
template <typename T>
class DynamicArray {
public:
    /* Default constructor: starts with no allocated heap memory. */
    DynamicArray() noexcept : data_(nullptr), size_(0), capacity_(0) {}

    /* Fill constructor: creates 'count' copies of 'value'. */
    explicit DynamicArray(size_t count, const T& value)
        : data_(nullptr), size_(count), capacity_(count) {
        if (count > 0) {
            data_ = new T[count];
            for (size_t i = 0; i < count; ++i) {
                data_[i] = value;
            }
        }
    }

    /* Copy constructor: performs a deep copy of another array. */
    DynamicArray(const DynamicArray& other)
        : data_(nullptr), size_(other.size_), capacity_(other.size_) {
        if (other.size_ > 0) {
            data_ = new T[other.size_];
            for (size_t i = 0; i < other.size_; ++i) {
                data_[i] = other.data_[i];
            }
        }
    }

    /*
     * Copy assignment operator:
     *   Uses the copy-and-swap idiom after guarding against self-assignment.
     *   If allocation fails, the existing array stays unmodified.
     */
    DynamicArray& operator=(const DynamicArray& other) {
        if (this == &other) {
            return *this;
        }
        DynamicArray copy(other);
        swap(copy);
        return *this;
    }

    /* Move constructor: transfers ownership of the heap pointer in O(1). */
    DynamicArray(DynamicArray&& other) noexcept
        : data_(other.data_), size_(other.size_), capacity_(other.capacity_) {
        other.data_ = nullptr;
        other.size_ = 0;
        other.capacity_ = 0;
    }

    /* Move assignment operator: releases old memory and steals 'other'. */
    DynamicArray& operator=(DynamicArray&& other) noexcept {
        if (this == &other) {
            return *this;
        }
        delete[] data_;
        data_ = other.data_;
        size_ = other.size_;
        capacity_ = other.capacity_;
        other.data_ = nullptr;
        other.size_ = 0;
        other.capacity_ = 0;
        return *this;
    }

    /* Destructor: releases the contiguous heap array. */
    ~DynamicArray() noexcept {
        delete[] data_;
    }

    /* Swaps internal pointers and counts with another array in O(1). */
    void swap(DynamicArray& other) noexcept {
        std::swap(data_, other.data_);
        std::swap(size_, other.size_);
        std::swap(capacity_, other.capacity_);
    }

    /*
     * Method: reserve
     *   Ensures capacity is at least 'new_capacity'.
     *   Allocates a larger array, moves existing elements over,
     *   and frees the old storage. Does nothing if capacity is sufficient.
     */
    void reserve(size_t new_capacity) {
        if (new_capacity <= capacity_) {
            return;
        }
        T* new_data = new T[new_capacity];
        for (size_t i = 0; i < size_; ++i) {
            new_data[i] = std::move(data_[i]);
        }
        delete[] data_;
        data_ = new_data;
        capacity_ = new_capacity;
    }

    /*
     * Method: push_back
     *   Appends a copy of 'value' at the end of the array.
     *   Doubles capacity automatically when size_ reaches capacity_.
     */
    void push_back(const T& value) {
        if (size_ == capacity_) {
            const size_t next_capacity = (capacity_ == 0) ? 8 : (capacity_ * 2);
            reserve(next_capacity);
        }
        data_[size_] = value;
        ++size_;
    }

    /*
     * Method: pop_back
     *   Removes the last element by shrinking size_.
     *   Throws out_of_range if called on an empty array.
     */
    void pop_back() {
        if (size_ == 0) {
            throw out_of_range("DynamicArray::pop_back on empty array");
        }
        --size_;
    }

    /*
     * Method: resize (default-fill overload)
     *   Shrinks size_ if new_size < size_, or grows and assigns default T()
     *   values to newly added slots if new_size > size_.
     */
    void resize(size_t new_size) {
        if (new_size > capacity_) {
            reserve(new_size);
        }
        for (size_t i = size_; i < new_size; ++i) {
            data_[i] = T();
        }
        size_ = new_size;
    }

    /*
     * Method: resize (value-fill overload)
     *   Shrinks size_ if new_size < size_, or grows and fills new slots
     *   with copies of 'value'.
     */
    void resize(size_t new_size, const T& value) {
        if (new_size > capacity_) {
            reserve(new_size);
        }
        for (size_t i = size_; i < new_size; ++i) {
            data_[i] = value;
        }
        size_ = new_size;
    }

    /* Resets element count to zero while keeping allocated capacity. */
    void clear() noexcept {
        size_ = 0;
    }

    /* Unchecked index access operators for fast loops. */
    T& operator[](size_t index) noexcept { return data_[index]; }
    const T& operator[](size_t index) const noexcept { return data_[index]; }

    /* Bounds-checked element access; throws out_of_range on invalid index. */
    T& at(size_t index) {
        if (index >= size_) {
            throw out_of_range("DynamicArray::at index out of range");
        }
        return data_[index];
    }

    const T& at(size_t index) const {
        if (index >= size_) {
            throw out_of_range("DynamicArray::at index out of range");
        }
        return data_[index];
    }

    /* Returns the first element, throwing if empty. */
    T& front() {
        if (size_ == 0) {
            throw out_of_range("DynamicArray::front on empty array");
        }
        return data_[0];
    }

    const T& front() const {
        if (size_ == 0) {
            throw out_of_range("DynamicArray::front on empty array");
        }
        return data_[0];
    }

    /* Returns the last element, throwing if empty. */
    T& back() {
        if (size_ == 0) {
            throw out_of_range("DynamicArray::back on empty array");
        }
        return data_[size_ - 1];
    }

    const T& back() const {
        if (size_ == 0) {
            throw out_of_range("DynamicArray::back on empty array");
        }
        return data_[size_ - 1];
    }

    /* Raw pointer accessors and basic size/capacity queries. */
    T* data() noexcept { return data_; }
    const T* data() const noexcept { return data_; }

    size_t size() const noexcept { return size_; }
    size_t capacity() const noexcept { return capacity_; }
    bool empty() const noexcept { return size_ == 0; }

    /* Simple pointer begin()/end() so range-based for loops work naturally. */
    T* begin() noexcept { return data_; }
    const T* begin() const noexcept { return data_; }
    T* end() noexcept { return data_ + size_; }
    const T* end() const noexcept { return data_ + size_; }

    /*
     * Method: print
     *   Prints up to 'max_items' elements to stdout using cout for
     *   quick inspection during debugging and project demonstrations.
     */
    void print(size_t max_items = 10) const {
        cout << "[";
        const size_t limit = (size_ < max_items) ? size_ : max_items;
        for (size_t i = 0; i < limit; ++i) {
            cout << data_[i];
            if (i + 1 < limit) {
                cout << ", ";
            }
        }
        if (size_ > max_items) {
            cout << ", ... (" << size_ << " total)";
        }
        cout << "]\n";
    }

private:
    T* data_;          /* Pointer to heap-allocated element buffer. */
    size_t size_;      /* Number of elements currently stored.      */
    size_t capacity_;  /* Total allocated slots in data_.           */
};

}  // namespace ilcde

#endif  // ILCDE_DS_DYNAMIC_ARRAY_HPP
