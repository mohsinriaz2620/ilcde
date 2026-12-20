#ifndef ILCDE_DS_DYNAMIC_ARRAY_HPP
#define ILCDE_DS_DYNAMIC_ARRAY_HPP

#include <cstddef>
#include <new>
#include <stdexcept>
#include <utility>

namespace ilcde::ds {

template <typename T>
class DynamicArray {
public:
    DynamicArray() noexcept : data_(nullptr), size_(0), capacity_(0) {}

    explicit DynamicArray(size_t count, const T& value)
        : data_(nullptr), size_(0), capacity_(0) {
        if (count > 0) {
            data_ = allocate(count);
            capacity_ = count;
            try {
                for (size_t i = 0; i < count; ++i) {
                    new (data_ + i) T(value);
                    ++size_;
                }
            } catch (...) {
                destroy_range(0, size_);
                deallocate(data_);
                data_ = nullptr;
                size_ = 0;
                capacity_ = 0;
                throw;
            }
        }
    }

    DynamicArray(const DynamicArray& other)
        : data_(nullptr), size_(0), capacity_(0) {
        if (other.size_ > 0) {
            data_ = allocate(other.size_);
            capacity_ = other.size_;
            try {
                for (size_t i = 0; i < other.size_; ++i) {
                    new (data_ + i) T(other.data_[i]);
                    ++size_;
                }
            } catch (...) {
                destroy_range(0, size_);
                deallocate(data_);
                data_ = nullptr;
                size_ = 0;
                capacity_ = 0;
                throw;
            }
        }
    }

    DynamicArray& operator=(const DynamicArray& other) {
        if (this == &other) {
            return *this;
        }
        DynamicArray copy(other);
        swap(copy);
        return *this;
    }

    DynamicArray(DynamicArray&& other) noexcept
        : data_(other.data_), size_(other.size_), capacity_(other.capacity_) {
        other.data_ = nullptr;
        other.size_ = 0;
        other.capacity_ = 0;
    }

    DynamicArray& operator=(DynamicArray&& other) noexcept {
        if (this == &other) {
            return *this;
        }
        destroy_range(0, size_);
        deallocate(data_);
        data_ = other.data_;
        size_ = other.size_;
        capacity_ = other.capacity_;
        other.data_ = nullptr;
        other.size_ = 0;
        other.capacity_ = 0;
        return *this;
    }

    ~DynamicArray() noexcept {
        destroy_range(0, size_);
        deallocate(data_);
    }

    void swap(DynamicArray& other) noexcept {
        std::swap(data_, other.data_);
        std::swap(size_, other.size_);
        std::swap(capacity_, other.capacity_);
    }

    void reserve(size_t new_capacity) {
        if (new_capacity <= capacity_) {
            return;
        }
        T* new_data = allocate(new_capacity);
        size_t constructed = 0;
        try {
            for (size_t i = 0; i < size_; ++i) {
                new (new_data + i) T(std::move_if_noexcept(data_[i]));
                ++constructed;
            }
        } catch (...) {
            for (size_t i = constructed; i > 0; --i) {
                new_data[i - 1].~T();
            }
            deallocate(new_data);
            throw;
        }
        destroy_range(0, size_);
        deallocate(data_);
        data_ = new_data;
        capacity_ = new_capacity;
    }

    void push_back(const T& value) {
        ensure_growth();
        new (data_ + size_) T(value);
        ++size_;
    }

    void push_back(T&& value) {
        ensure_growth();
        new (data_ + size_) T(std::move(value));
        ++size_;
    }

    template <typename... Args>
    T& emplace_back(Args&&... args) {
        ensure_growth();
        T* ptr = new (data_ + size_) T(std::forward<Args>(args)...);
        ++size_;
        return *ptr;
    }

    void pop_back() {
        if (size_ == 0) {
            throw std::out_of_range("DynamicArray::pop_back on empty array");
        }
        --size_;
        data_[size_].~T();
    }

    void resize(size_t new_size) {
        if (new_size < size_) {
            destroy_range(new_size, size_);
            size_ = new_size;
        } else if (new_size > size_) {
            reserve(new_size);
            for (size_t i = size_; i < new_size; ++i) {
                new (data_ + i) T();
                ++size_;
            }
        }
    }

    void resize(size_t new_size, const T& value) {
        if (new_size < size_) {
            destroy_range(new_size, size_);
            size_ = new_size;
        } else if (new_size > size_) {
            reserve(new_size);
            for (size_t i = size_; i < new_size; ++i) {
                new (data_ + i) T(value);
                ++size_;
            }
        }
    }

    void clear() noexcept {
        destroy_range(0, size_);
        size_ = 0;
    }

    T& operator[](size_t index) noexcept { return data_[index]; }
    const T& operator[](size_t index) const noexcept { return data_[index]; }

    T& at(size_t index) {
        if (index >= size_) {
            throw std::out_of_range("DynamicArray::at index out of range");
        }
        return data_[index];
    }

    const T& at(size_t index) const {
        if (index >= size_) {
            throw std::out_of_range("DynamicArray::at index out of range");
        }
        return data_[index];
    }

    T& front() {
        if (size_ == 0) {
            throw std::out_of_range("DynamicArray::front on empty array");
        }
        return data_[0];
    }

    const T& front() const {
        if (size_ == 0) {
            throw std::out_of_range("DynamicArray::front on empty array");
        }
        return data_[0];
    }

    T& back() {
        if (size_ == 0) {
            throw std::out_of_range("DynamicArray::back on empty array");
        }
        return data_[size_ - 1];
    }

    const T& back() const {
        if (size_ == 0) {
            throw std::out_of_range("DynamicArray::back on empty array");
        }
        return data_[size_ - 1];
    }

    T* data() noexcept { return data_; }
    const T* data() const noexcept { return data_; }

    size_t size() const noexcept { return size_; }
    size_t capacity() const noexcept { return capacity_; }
    bool empty() const noexcept { return size_ == 0; }

    T* begin() noexcept { return data_; }
    const T* begin() const noexcept { return data_; }
    const T* cbegin() const noexcept { return data_; }

    T* end() noexcept { return data_ + size_; }
    const T* end() const noexcept { return data_ + size_; }
    const T* cend() const noexcept { return data_ + size_; }

private:
    static T* allocate(size_t count) {
        return static_cast<T*>(::operator new(count * sizeof(T)));
    }

    static void deallocate(T* ptr) noexcept {
        ::operator delete(ptr);
    }

    void destroy_range(size_t from, size_t to) noexcept {
        for (size_t i = to; i > from; --i) {
            data_[i - 1].~T();
        }
    }

    void ensure_growth() {
        if (size_ == capacity_) {
            const size_t next_capacity = (capacity_ == 0) ? 8 : (capacity_ * 2);
            reserve(next_capacity);
        }
    }

    T* data_;
    size_t size_;
    size_t capacity_;
};

}  // namespace ilcde::ds

#endif  // ILCDE_DS_DYNAMIC_ARRAY_HPP
