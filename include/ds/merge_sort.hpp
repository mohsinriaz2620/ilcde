#ifndef ILCDE_DS_MERGE_SORT_HPP
#define ILCDE_DS_MERGE_SORT_HPP

#include <cstddef>
#include <new>
#include <utility>

#include "ds/dynamic_array.hpp"

namespace ilcde::ds {

namespace detail {

template <typename T, typename Compare>
void merge_sort_impl(T* arr, T* aux, size_t left, size_t right, Compare& comp) {
    if (right - left <= 1) {
        return;
    }
    const size_t mid = left + (right - left) / 2;
    merge_sort_impl(arr, aux, left, mid, comp);
    merge_sort_impl(arr, aux, mid, right, comp);

    size_t i = left;
    size_t j = mid;
    size_t k = left;
    size_t constructed = 0;

    try {
        while (i < mid && j < right) {
            // Strict stability: when right is not strictly less than left, keep left first.
            if (!comp(arr[j], arr[i])) {
                new (aux + k) T(std::move(arr[i]));
                ++i;
            } else {
                new (aux + k) T(std::move(arr[j]));
                ++j;
            }
            ++k;
            ++constructed;
        }
        while (i < mid) {
            new (aux + k) T(std::move(arr[i]));
            ++i;
            ++k;
            ++constructed;
        }
        while (j < right) {
            new (aux + k) T(std::move(arr[j]));
            ++j;
            ++k;
            ++constructed;
        }
        for (size_t idx = left; idx < right; ++idx) {
            arr[idx] = std::move(aux[idx]);
            aux[idx].~T();
        }
    } catch (...) {
        for (size_t idx = left; idx < left + constructed; ++idx) {
            aux[idx].~T();
        }
        throw;
    }
}

}  // namespace detail

template <typename T, typename Compare>
void merge_sort(DynamicArray<T>& arr, Compare comp) {
    const size_t n = arr.size();
    if (n <= 1) {
        return;
    }
    T* aux = static_cast<T*>(::operator new(n * sizeof(T)));
    try {
        detail::merge_sort_impl(arr.data(), aux, 0, n, comp);
    } catch (...) {
        ::operator delete(aux);
        throw;
    }
    ::operator delete(aux);
}

template <typename T>
void merge_sort(DynamicArray<T>& arr) {
    merge_sort(arr, [](const T& a, const T& b) { return a < b; });
}

}  // namespace ilcde::ds

#endif  // ILCDE_DS_MERGE_SORT_HPP
