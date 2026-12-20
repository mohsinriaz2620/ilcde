#ifndef ILCDE_DS_QUEUE_HPP
#define ILCDE_DS_QUEUE_HPP

#include <cstddef>
#include <new>
#include <stdexcept>
#include <utility>

namespace ilcde::ds {

template <typename T>
class Queue {
public:
    Queue() noexcept : data_(nullptr), head_(0), tail_(0), size_(0), capacity_(0) {}

    Queue(const Queue& other)
        : data_(nullptr), head_(0), tail_(0), size_(0), capacity_(0) {
        if (other.size_ > 0) {
            data_ = allocate(other.size_);
            capacity_ = other.size_;
            try {
                for (size_t i = 0; i < other.size_; ++i) {
                    const size_t src_idx = (other.head_ + i) % other.capacity_;
                    new (data_ + i) T(other.data_[src_idx]);
                    ++size_;
                }
                tail_ = size_ % capacity_;
            } catch (...) {
                clear_and_free();
                throw;
            }
        }
    }

    Queue& operator=(const Queue& other) {
        if (this == &other) {
            return *this;
        }
        Queue copy(other);
        swap(copy);
        return *this;
    }

    Queue(Queue&& other) noexcept
        : data_(other.data_), head_(other.head_), tail_(other.tail_),
          size_(other.size_), capacity_(other.capacity_) {
        other.data_ = nullptr;
        other.head_ = 0;
        other.tail_ = 0;
        other.size_ = 0;
        other.capacity_ = 0;
    }

    Queue& operator=(Queue&& other) noexcept {
        if (this == &other) {
            return *this;
        }
        clear_and_free();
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

    ~Queue() noexcept {
        clear_and_free();
    }

    void swap(Queue& other) noexcept {
        std::swap(data_, other.data_);
        std::swap(head_, other.head_);
        std::swap(tail_, other.tail_);
        std::swap(size_, other.size_);
        std::swap(capacity_, other.capacity_);
    }

    void enqueue(const T& value) {
        ensure_growth();
        new (data_ + tail_) T(value);
        tail_ = (tail_ + 1) % capacity_;
        ++size_;
    }

    void enqueue(T&& value) {
        ensure_growth();
        new (data_ + tail_) T(std::move(value));
        tail_ = (tail_ + 1) % capacity_;
        ++size_;
    }

    T dequeue() {
        if (size_ == 0) {
            throw std::out_of_range("Queue::dequeue on empty queue");
        }
        T result(std::move(data_[head_]));
        data_[head_].~T();
        head_ = (head_ + 1) % capacity_;
        --size_;
        return result;
    }

    void pop() {
        if (size_ == 0) {
            throw std::out_of_range("Queue::pop on empty queue");
        }
        data_[head_].~T();
        head_ = (head_ + 1) % capacity_;
        --size_;
    }

    T& front() {
        if (size_ == 0) {
            throw std::out_of_range("Queue::front on empty queue");
        }
        return data_[head_];
    }

    const T& front() const {
        if (size_ == 0) {
            throw std::out_of_range("Queue::front on empty queue");
        }
        return data_[head_];
    }

    void clear() noexcept {
        for (size_t i = 0; i < size_; ++i) {
            data_[(head_ + i) % capacity_].~T();
        }
        head_ = 0;
        tail_ = 0;
        size_ = 0;
    }

    size_t size() const noexcept { return size_; }
    size_t capacity() const noexcept { return capacity_; }
    bool empty() const noexcept { return size_ == 0; }

private:
    static T* allocate(size_t count) {
        return static_cast<T*>(::operator new(count * sizeof(T)));
    }

    static void deallocate(T* ptr) noexcept {
        ::operator delete(ptr);
    }

    void clear_and_free() noexcept {
        clear();
        deallocate(data_);
        data_ = nullptr;
        capacity_ = 0;
    }

    void ensure_growth() {
        if (size_ < capacity_) {
            return;
        }
        const size_t new_capacity = (capacity_ == 0) ? 8 : (capacity_ * 2);
        T* new_data = allocate(new_capacity);
        size_t constructed = 0;
        try {
            for (size_t i = 0; i < size_; ++i) {
                const size_t src_idx = (head_ + i) % capacity_;
                new (new_data + i) T(std::move_if_noexcept(data_[src_idx]));
                ++constructed;
            }
        } catch (...) {
            for (size_t i = constructed; i > 0; --i) {
                new_data[i - 1].~T();
            }
            deallocate(new_data);
            throw;
        }
        for (size_t i = 0; i < size_; ++i) {
            data_[(head_ + i) % capacity_].~T();
        }
        deallocate(data_);
        data_ = new_data;
        capacity_ = new_capacity;
        head_ = 0;
        tail_ = size_;
    }

    T* data_;
    size_t head_;
    size_t tail_;
    size_t size_;
    size_t capacity_;
};

}  // namespace ilcde::ds

#endif  // ILCDE_DS_QUEUE_HPP
