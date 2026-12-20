/*
 * File: include/ds/merge_sort.hpp
 * Purpose:
 *   Custom stable Merge Sort over DynamicArray<T>.
 *   Used in ILCDE to rank discovered log templates by frequency or space
 *   contribution in performance reports (SRS Section 6.1.D).
 *
 * Key Idea:
 *   Recursively divides the array into two halves, sorts each half, and
 *   merges them using a single pre-allocated temporary buffer (new T[n]).
 *   Comparing with !(arr[j] < arr[i]) ensures equal elements always keep
 *   their original relative order (strict stability).
 *
 * Complexity Summary:
 *   - Time (best, avg, worst): O(n log n)
 *   - Auxiliary Space:         O(n)
 */

#ifndef ILCDE_DS_MERGE_SORT_HPP
#define ILCDE_DS_MERGE_SORT_HPP

#include <cstddef>
#include <iostream>
#include <utility>

#include "ds/dynamic_array.hpp"

namespace ilcde {

using namespace std;

/*
 * Function: merge_halves
 *   Merges two adjacent sorted subarrays [left, mid) and [mid, right)
 *   into the temporary buffer 'temp', then copies the merged result back
 *   into 'arr'. Uses operator< only so no extra comparator template is needed.
 */
template <typename T>
void merge_halves(T* arr, T* temp, size_t left, size_t mid, size_t right) {
    size_t i = left;   /* Cursor for left half  [left, mid)  */
    size_t j = mid;    /* Cursor for right half [mid, right) */
    size_t k = left;   /* Write cursor in temp               */

    while (i < mid && j < right) {
        /*
         * Stability rule: if right element is NOT strictly smaller than left
         * element, pick left first so equal keys retain original order.
         */
        if (!(arr[j] < arr[i])) {
            temp[k] = std::move(arr[i]);
            ++i;
        } else {
            temp[k] = std::move(arr[j]);
            ++j;
        }
        ++k;
    }

    /* Copy any leftover elements from the left or right half. */
    while (i < mid) {
        temp[k++] = std::move(arr[i++]);
    }
    while (j < right) {
        temp[k++] = std::move(arr[j++]);
    }

    /* Move sorted segment back into the original array. */
    for (size_t idx = left; idx < right; ++idx) {
        arr[idx] = std::move(temp[idx]);
    }
}

/*
 * Function: merge_sort_range
 *   Recursively splits [left, right) at its midpoint until subarrays have
 *   length <= 1, then merges sorted halves on the way back up.
 */
template <typename T>
void merge_sort_range(T* arr, T* temp, size_t left, size_t right) {
    if (right - left <= 1) {
        return;
    }
    const size_t mid = left + (right - left) / 2;
    merge_sort_range(arr, temp, left, mid);
    merge_sort_range(arr, temp, mid, right);
    merge_halves(arr, temp, left, mid, right);
}

/*
 * Function: merge_sort
 *   Public entry point that sorts 'arr' in ascending order of operator<.
 *   Allocates the temporary buffer once per call to avoid repeated heap
 *   allocations inside the recursion.
 */
template <typename T>
void merge_sort(DynamicArray<T>& arr) {
    const size_t n = arr.size();
    if (n <= 1) {
        return;
    }
    T* temp = new T[n];
    merge_sort_range(arr.data(), temp, 0, n);
    delete[] temp;
}

}  // namespace ilcde

#endif  // ILCDE_DS_MERGE_SORT_HPP
