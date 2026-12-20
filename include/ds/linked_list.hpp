/*
 * File: include/ds/linked_list.hpp
 * Purpose:
 *   Custom singly linked list implementation for ILCDE.
 *   Used primarily for separate-chaining collision resolution inside
 *   HashTable buckets (SRS Section 6.1.B).
 *
 * Key Idea:
 *   Maintains both head_ and tail_ pointers so insertions at either end
 *   run in O(1) time. Traversals use simple textbook Node* pointers via
 *   get_head() instead of custom iterator wrapper classes.
 *
 * Complexity Summary:
 *   - push_front / push_back: O(1)
 *   - contains / remove:      O(n)
 *   - Space:                  O(n)
 */

#ifndef ILCDE_DS_LINKED_LIST_HPP
#define ILCDE_DS_LINKED_LIST_HPP

#include <cstddef>
#include <iostream>
#include <utility>

namespace ilcde {

using namespace std;

/*
 * Class: LinkedList<T>
 *   Simple singly linked list storing nodes of type T.
 *   Supports deep copy, move semantics, indexed removal, value removal,
 *   pointer traversal, and console printing via cout.
 */
template <typename T>
class LinkedList {
public:
    /*
     * Struct: Node
     *   One element in the singly linked chain, holding the stored value
     *   and a pointer to the next node (or nullptr at the tail).
     */
    struct Node {
        T data;
        Node* next;

        Node(const T& val, Node* nxt = nullptr) : data(val), next(nxt) {}
    };

    /* Default constructor: initializes an empty list. */
    LinkedList() noexcept : head_(nullptr), tail_(nullptr), size_(0) {}

    /* Copy constructor: deep-copies every node in original order. */
    LinkedList(const LinkedList& other) : head_(nullptr), tail_(nullptr), size_(0) {
        Node* curr = other.head_;
        while (curr != nullptr) {
            push_back(curr->data);
            curr = curr->next;
        }
    }

    /*
     * Copy assignment operator:
     *   Guarded against self-assignment; copies nodes into a temporary
     *   list and swaps pointers for clean exception safety.
     */
    LinkedList& operator=(const LinkedList& other) {
        if (this == &other) {
            return *this;
        }
        LinkedList copy(other);
        swap(copy);
        return *this;
    }

    /* Move constructor: steals head_, tail_, and size_ in O(1). */
    LinkedList(LinkedList&& other) noexcept
        : head_(other.head_), tail_(other.tail_), size_(other.size_) {
        other.head_ = nullptr;
        other.tail_ = nullptr;
        other.size_ = 0;
    }

    /* Move assignment operator: frees existing nodes and takes 'other'. */
    LinkedList& operator=(LinkedList&& other) noexcept {
        if (this == &other) {
            return *this;
        }
        clear();
        head_ = other.head_;
        tail_ = other.tail_;
        size_ = other.size_;
        other.head_ = nullptr;
        other.tail_ = nullptr;
        other.size_ = 0;
        return *this;
    }

    /* Destructor: deletes every dynamically allocated node. */
    ~LinkedList() noexcept {
        clear();
    }

    /* Swaps list pointers and size with another LinkedList in O(1). */
    void swap(LinkedList& other) noexcept {
        std::swap(head_, other.head_);
        std::swap(tail_, other.tail_);
        std::swap(size_, other.size_);
    }

    /*
     * Method: push_front
     *   Allocates a new node and links it before the current head_.
     *   Updates tail_ as well when inserting into an empty list.
     */
    void push_front(const T& value) {
        Node* node = new Node(value, head_);
        head_ = node;
        if (tail_ == nullptr) {
            tail_ = node;
        }
        ++size_;
    }

    /*
     * Method: push_back
     *   Allocates a new node and attaches it after tail_.
     *   If the list is empty, both head_ and tail_ point to the new node.
     */
    void push_back(const T& value) {
        Node* node = new Node(value, nullptr);
        if (tail_ == nullptr) {
            head_ = node;
            tail_ = node;
        } else {
            tail_->next = node;
            tail_ = node;
        }
        ++size_;
    }

    /*
     * Method: get_head
     *   Exposes the starting Node* pointer for direct textbook traversal:
     *   for (Node* curr = list.get_head(); curr != nullptr; curr = curr->next)
     */
    Node* get_head() noexcept { return head_; }
    const Node* get_head() const noexcept { return head_; }

    /*
     * Method: remove_at
     *   Unlinks and deletes the node at 0-based position 'index'.
     *   Carefully updates head_ if deleting index 0 and tail_ if deleting
     *   the last node. Returns false if index is out of bounds.
     */
    bool remove_at(size_t index) {
        if (index >= size_) {
            return false;
        }
        Node* prev = nullptr;
        Node* curr = head_;
        for (size_t i = 0; i < index; ++i) {
            prev = curr;
            curr = curr->next;
        }
        if (prev == nullptr) {
            head_ = curr->next;
        } else {
            prev->next = curr->next;
        }
        if (curr == tail_) {
            tail_ = prev;
        }
        delete curr;
        --size_;
        return true;
    }

    /*
     * Method: remove_value
     *   Searches linearly for the first node matching 'target' (operator==),
     *   unlinks and deletes it, and keeps head_/tail_ consistent.
     *   Returns true if a node was removed, false otherwise.
     */
    bool remove_value(const T& target) {
        Node* prev = nullptr;
        Node* curr = head_;
        while (curr != nullptr) {
            if (curr->data == target) {
                if (prev == nullptr) {
                    head_ = curr->next;
                } else {
                    prev->next = curr->next;
                }
                if (curr == tail_) {
                    tail_ = prev;
                }
                delete curr;
                --size_;
                return true;
            }
            prev = curr;
            curr = curr->next;
        }
        return false;
    }

    /* Checks whether a node equal to 'target' exists in the list. */
    bool contains(const T& target) const {
        const Node* curr = head_;
        while (curr != nullptr) {
            if (curr->data == target) {
                return true;
            }
            curr = curr->next;
        }
        return false;
    }

    /* Deletes all nodes and resets head_, tail_, and size_ to empty. */
    void clear() noexcept {
        Node* curr = head_;
        while (curr != nullptr) {
            Node* next_node = curr->next;
            delete curr;
            curr = next_node;
        }
        head_ = nullptr;
        tail_ = nullptr;
        size_ = 0;
    }

    size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }

    /*
     * Method: print
     *   Prints the linked chain in textbook format: head -> a -> b -> NULL.
     */
    void print() const {
        cout << "head -> ";
        const Node* curr = head_;
        while (curr != nullptr) {
            cout << curr->data << " -> ";
            curr = curr->next;
        }
        cout << "NULL\n";
    }

private:
    Node* head_;   /* First node in the chain (nullptr if empty). */
    Node* tail_;   /* Last node in the chain (nullptr if empty).  */
    size_t size_;  /* Total number of nodes currently stored.     */
};

}  // namespace ilcde

#endif  // ILCDE_DS_LINKED_LIST_HPP
