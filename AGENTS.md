# ILCDE Project Coding Style & Agent Rules

These rules apply to **every file and every phase** in this repository. All agents working on ILCDE must follow them without exception.

---

## 1. Limit Template Usage
- **Prefer concrete non-template classes** whenever the data types are fixed or known (for example, `HashTable` maps `string` keys to `int` values without any template parameters).
- **Only use a single simple `template <typename T>`** for genuinely generic container structures and sorting (`DynamicArray<T>`, `LinkedList<T>`, `Queue<T>`, `Stack<T>`, and `merge_sort<T>`).
- **Avoid advanced or noisy template machinery:**
  - Do **not** use variadic templates (`template <typename... Args>`, `emplace_back`).
  - Do **not** pass functor, predicate, comparator, or hasher types as template parameters.
  - Do **not** use raw `::operator new` / `::operator delete`, placement `new`, or manual destructor calls (`~T()`). Use standard textbook `new T[...]`, `delete[]`, `new Node(...)`, and `delete`.
  - Do **not** write verbose custom `Iterator` / `ConstIterator` boilerplate classes; expose straightforward accessors such as `get_head()`, `operator[]`, or index loops.
- Test harnesses (e.g., `tests/test_ds.cpp`) should use concrete function pointers (`void (*)()`) rather than template helper wrappers.

## 2. Standard Libraries & Namespaces
- Include standard, familiar C++ headers where useful — notably `#include <iostream>` and `#include <string>` (alongside `<cstddef>`, `<cstdint>`, `<stdexcept>`, `<utility>` as needed).
- Provide clean `cout`-based inspection helpers (`print()` / `print_stats()`) on core data structures where helpful for debugging and demonstration.
- Use a single **flat namespace**: `namespace ilcde`.
  - In **header files (`.hpp`)**, place `using namespace std;` *inside* `namespace ilcde {` so code stays concise without polluting global scope.
  - In **source files (`.cpp`)**, write `using namespace std;` and `using namespace ilcde;` near the top of the file.

## 3. Explanatory Block Comments (`/* ... */`)
- Every `.hpp` and `.cpp` file **must** begin with a clear `/* ... */` block comment documenting:
  - File name and purpose
  - Related SRS section / requirement IDs
  - Key design or algorithmic idea
  - Time and space complexity summary
- Every class, struct, and non-trivial method or algorithm **must** have a multi-line `/* ... */` block comment explaining *why* and *how* it works step by step (so students, teammates, and evaluators can read the code effortlessly).

## 4. Phase Gate & Pre-Commit Verification Protocol
- **Never advance to the next SDLC phase** without explicit user approval.
- Before committing any phase work to local Git:
  1. Build with strict flags: `g++ -std=c++17 -O3 -Wall -Wextra -Werror -Iinclude` (zero warnings, zero errors).
  2. Run all relevant unit/system tests and verify 100% pass.
  3. Record exact local timestamps (`YYYY-MM-DD HH:MM:SS +05:00`), test metrics, and fixes inside `status.md`.
  4. Run `git status` and `git diff --stat` to confirm clean staging and that `bin/` stays ignored.
  5. Commit cleanly to local Git (`main`). Each commit retains its own timestamp and counts per day when pushed to GitHub.
