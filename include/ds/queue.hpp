/*
 * File: include/ds/queue.hpp
 * Purpose:
 *   Custom circular ring-buffer FIFO (First-In, First-Out) queue for ILCDE.
 *   Supports sequential log entry buffering across pipeline stages
 *   (SRS Section 6.1.E).
 *
 * Key Idea:
 *   Uses head_ and tail_ indices wrapping around a heap array with modulo
 *   arithmetic (% capacity_). When the ring fills up, capacity doubles and
 *   wrapped elements are copied out linearly starting at index 0.
 *
 * Complexity Summary:
 *   - enqueue: O(1) amortized, O(n) on resize
 *   - dequeue: O(1)
 *   - front:   O(1)
 *   - Space:   O(capacity)
 */

#ifndef ILCDE_DS_QUEUE_HPP
#define ILCDE_DS_QUEUE_HPP

#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace ilcde {

using namespace std;

/*
 * Class: Queue<T>
 *   Circular array queue using standard new T[] / delete[] storage
 *   and a single template parameter T.
 */
template <typename T>
class Queue {
public:
    /* Default constructor: starts with no allocated buffer. */
    Queue() noexcept : data_(nullptr), head_(0), tail_(0), size_(0), capacity_(0) {}

    /* Copy constructor: unrolls elements from 'other' in FIFO order. */
    Queue(const Queue& other)
        : data_(nullptr), head_(0), tail_(0), size_(other.size_), capacity_(other.size_) {
        if (other.size_ > 0) {
            data_ = new T[other.size_];
            for (size_t i = 0; i < other.size_; ++i) {
                const size_t src_idx = (other.head_ + i) % other.capacity_;
                data_[i] = other.data_[src_idx];
            }
            tail_ = 0; /* Full buffer wraps tail_ back to index 0. */
        }
    }

    /* Copy assignment operator with self-assignment guard. */
    Queue& operator=(const Queue& other) {
        if (this == &other) {
            return *this;
        }
        Queue copy(other);
        swap(copy);
        return *this;
    }

    /* Move constructor: transfers ownership of the ring buffer in O(1). */
    Queue(Queue&& other) noexcept
        : data_(other.data_),
          head_(other.head_),
          tail_(other.tail_),
          size_(other.size_),
          capacity_(other.capacity_) {
        other.data_ = nullptr;
        other.head_ = 0;
        other.tail_ = 0;
        other.size_ = 0;
        other.capacity_ = 0;
    }

    /* Move assignment operator: releases old buffer and steals 'other'. */
    Queue& operator=(Queue&& other) noexcept {
        if (this == &other) {
            return *this;
        }
        delete[] data_;
        data_ = other.data_;
        head_ = other.head_;
        tail_ = other.tail_;
        size_ = other.size_;
        capacity_ = other.capacity_;
        other.data_ = nullptr;
        other.head_ = 0;
        other.tail_ = 0;
        other.size_ = 0;
        other.capacity_ = 0;
        return *this;
    }

    /* Destructor: releases the ring buffer array. */
    ~Queue() noexcept {
        delete[] data_;
    }

    /* Swaps all fields with another Queue in O(1). */
    void swap(Queue& other) noexcept {
        std::swap(data_, other.data_);
        std::swap(head_, other.head_);
        std::swap(tail_, other.tail_);
        std::swap(size_, other.size_);
        std::swap(capacity_, other.capacity_);
    }

    /*
     * Method: enqueue
     *   Adds 'value' to the back of the queue (at tail_) and advances
     *   tail_ circularly. Doubles buffer capacity first if full.
     */
    void enqueue(const T& value) {
        if (size_ == capacity_) {
            grow();
        }
        data_[tail_] = value;
        tail_ = (tail_ + 1) % capacity_;
        ++size_;
    }

    /*
     * Method: dequeue
     *   Removes and returns the oldest element at head_.
     *   Throws out_of_range if the queue is empty.
     */
    T dequeue() {
        if (size_ == 0) {
            throw out_of_range("Queue::dequeue on empty queue");
        }
        T result = std::move(data_[head_]);
        head_ = (head_ + 1) % capacity_;
        --size_;
        return result;
    }

    /* Removes the front element without returning it. */
    void pop() {
        if (size_ == 0) {
            throw out_of_range("Queue::pop on empty queue");
        }
        head_ = (head_ + 1) % capacity_;
        --size_;
    }

    /* Returns a reference to the front element without removing it. */
    T& front() {
        if (size_ == 0) {
            throw out_of_range("Queue::front on empty queue");
        }
        return data_[head_];
    }

    const T& front() const {
        if (size_ == 0) {
            throw out_of_range("Queue::front on empty queue");
        }
        return data_[head_];
    }

    /* Resets indices and count to empty while keeping buffer allocated. */
    void clear() noexcept {
        head_ = 0;
        tail_ = 0;
        size_ = 0;
    }

    size_t size() const noexcept { return size_; }
    size_t capacity() const noexcept { return capacity_; }
    bool empty() const noexcept { return size_ == 0; }

    /* Prints queue contents in FIFO order from front to back via cout. */
    void print(size_t max_items = 10) const {
        cout << "front [";
        const size_t limit = (size_ < max_items) ? size_ : max_items;
        for (size_t i = 0; i < limit; ++i) {
            cout << data_[(head_ + i) % capacity_];
            if (i + 1 < limit) {
                cout << ", ";
            }
        }
        if (size_ > max_items) {
            cout << ", ... (" << size_ << " total)";
        }
        cout << "] back\n";
    }

private:
    /*
     * Method: grow
     *   Doubles the ring buffer capacity (starting at 8) and unrolls the
     *   circular elements so index 0 holds the front item again.
     */
    void grow() {
        const size_t new_capacity = (capacity_ == 0) ? 8 : (capacity_ * 2);
        T* new_data = new T[new_capacity];
        for (size_t i = 0; i < size_; ++i) {
            const size_t src_idx = (head_ + i) % capacity_;
            new_data[i] = std::move(data_[src_idx]);
        }
        delete[] data_;
        data_ = new_data;
        capacity_ = new_capacity;
        head_ = 0;
        tail_ = size_;
    }

    T* data_;          /* Circular heap buffer.                     */
    size_t head_;      /* Index of the next item to dequeue.        */
    size_t tail_;      /* Index where the next enqueue is written.  */
    size_t size_;      /* Number of elements currently queued.      */
    size_t capacity_;  /* Total slots in data_.                     */
};

}  // namespace ilcde

#endif  // ILCDE_DS_QUEUE_HPP
