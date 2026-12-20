# ILCDE Project Coding Style & Agent Rules

These rules apply to **every file and every phase** in this repository. All agents working on ILCDE must follow them without exception.

---

## 0. Global Memory Persistence Rule
- Whenever the user gives a global coding style, naming, or workflow preference during a conversation, **immediately record it in `AGENTS.md` and mirror it in `status.md`** so future turns and agents apply it automatically.

---

## 1. Simple C++ & Limited Template Usage
- **Prefer concrete non-template classes, structs, and functions** whenever the data types are fixed or known (for example, `HashTable`, `InputHandler`, `Preprocessor`, `PatternDeduplicator`, `IRSerializer`).
- **Only use `template`** when genuinely necessary and helpful (currently only the single simple `template <typename T>` on generic containers and sorting: `DynamicArray<T>`, `LinkedList<T>`, `Queue<T>`, `Stack<T>`, and `merge_sort<T>`).
- **Avoid unnecessary advanced C++ keywords and boilerplate** unless genuinely needed:
  - Do **not** use variadic templates (`template <typename... Args>`, `emplace_back`).
  - Do **not** pass functor, predicate, comparator, or hasher types as template parameters.
  - Do **not** use raw `::operator new` / `::operator delete`, placement `new`, or manual destructor calls (`~T()`). Use standard textbook `new T[...]`, `delete[]`, `new Node(...)`, and `delete`.
  - Do **not** write verbose custom `Iterator` / `ConstIterator` boilerplate classes; expose straightforward accessors such as `get_head()`, `operator[]`, or index loops.
  - In **Phase 2–4 application modules**, avoid unnecessary `noexcept`, `constexpr`, rvalue move constructors/assignments (`&&`, `std::move`), `string_view`, or verbose casts when clean, straightforward C++ (`const string&`, plain constructors, simple loops, `<iostream>`, `<fstream>`) works cleanly.
- Test harnesses (`tests/test_ds.cpp`, `tests/test_phase2.cpp`, etc.) must use concrete function pointers (`void (*)()`) rather than template helper wrappers.

## 2. Standard Libraries & Namespaces
- Include standard, familiar C++ headers where useful — notably `#include <iostream>`, `#include <fstream>`, and `#include <string>` (alongside `<cstddef>`, `<cstdint>`, `<cstdio>`, `<stdexcept>` as needed).
- Provide clean `cout`-based inspection helpers (`print()` / `print_stats()` / `print_summary()`) on core data structures and structs where helpful for debugging and demonstration.
- Use a single **flat namespace**: `namespace ilcde`.
  - In **header files (`.hpp`)**, place `using namespace std;` *inside* `namespace ilcde {` so code stays concise without polluting global scope.
  - In **source files (`.cpp`) and test files**, write `using namespace std;` and `using namespace ilcde;` near the top of the file.

## 3. Explanatory Block Comments (`/* ... */`)
- Every `.hpp` and `.cpp` file **must** begin with a clear `/* ... */` block comment documenting:
  - File name and purpose
  - Related SRS section / requirement IDs
  - Key design or algorithmic idea
  - Time and space complexity summary
- Every class, struct, and non-trivial method or algorithm **must** have a multi-line `/* ... */` block comment explaining *why* and *how* it works step by step (so students, teammates, and evaluators can read the code effortlessly).

## 4. Phase Gate, Granular Sub-Phase Commits & Pre-Commit Verification Protocol
- **Never advance to the next SDLC phase or sub-phase** without explicit user approval.
- For multi-part phases (such as Phase 2's three parts: `2.1`, `2.2`, `2.3`), make a **separate verified, timestamped Git commit** for each sub-part.
- Before committing any work to local Git:
  1. Build with strict flags: `g++ -std=c++17 -O3 -Wall -Wextra -Werror -Iinclude` (zero warnings, zero errors).
  2. Run all relevant unit/system tests (including regression tests from prior phases) and verify 100% pass.
  3. Record exact local timestamps (`YYYY-MM-DD HH:MM:SS +05:00`), test metrics, and **every issue, bug, build error, environment limitation, or design problem encountered — along with its root cause and exact solution — inside the "Issues, Problems & Solutions Log" section of `status.md`**.
  4. Run `git status` and `git diff --stat` to confirm clean staging and that `bin/` stays ignored.
  5. Commit cleanly to local Git (`main`). Each commit retains its own timestamp and counts per day when pushed to GitHub.
  6. **Push to GitHub (`git push origin main`)** after every verified sub-phase / phase commit whenever `origin` is configured.
