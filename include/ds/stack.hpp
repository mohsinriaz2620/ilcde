#ifndef ILCDE_DS_STACK_HPP
#define ILCDE_DS_STACK_HPP

#include <cstddef>
#include <stdexcept>
#include <utility>

#include "ds/dynamic_array.hpp"

namespace ilcde::ds {

template <typename T>
class Stack {
public:
    Stack() noexcept = default;

    void push(const T& value) {
        data_.push_back(value);
    }

    void push(T&& value) {
        data_.push_back(std::move(value));
    }

    T pop_value() {
        if (data_.empty()) {
            throw std::out_of_range("Stack::pop_value on empty stack");
        }
        T result(std::move(data_.back()));
        data_.pop_back();
        return result;
    }

    void pop() {
        if (data_.empty()) {
            throw std::out_of_range("Stack::pop on empty stack");
        }
        data_.pop_back();
    }

    T& top() {
        if (data_.empty()) {
            throw std::out_of_range("Stack::top on empty stack");
        }
        return data_.back();
    }

    const T& top() const {
        if (data_.empty()) {
            throw std::out_of_range("Stack::top on empty stack");
        }
        return data_.back();
    }

    size_t size() const noexcept { return data_.size(); }
    bool empty() const noexcept { return data_.empty(); }
    void clear() noexcept { data_.clear(); }

private:
    DynamicArray<T> data_;
};

}  // namespace ilcde::ds

#endif  // ILCDE_DS_STACK_HPP
