#ifndef ILCDE_DS_LINKED_LIST_HPP
#define ILCDE_DS_LINKED_LIST_HPP

#include <cstddef>
#include <iterator>
#include <utility>

namespace ilcde::ds {

template <typename T>
class LinkedList {
private:
    struct Node {
        T value;
        Node* next;

        template <typename... Args>
        explicit Node(Node* next_node, Args&&... args)
            : value(std::forward<Args>(args)...), next(next_node) {}
    };

public:
    class ConstIterator;

    class Iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = T;
        using difference_type = std::ptrdiff_t;
        using pointer = T*;
        using reference = T&;

        explicit Iterator(Node* node) noexcept : node_(node) {}

        T& operator*() const noexcept { return node_->value; }
        T* operator->() const noexcept { return &node_->value; }

        Iterator& operator++() noexcept {
            node_ = node_->next;
            return *this;
        }

        Iterator operator++(int) noexcept {
            Iterator tmp(*this);
            node_ = node_->next;
            return tmp;
        }

        bool operator==(const Iterator& other) const noexcept { return node_ == other.node_; }
        bool operator!=(const Iterator& other) const noexcept { return node_ != other.node_; }

    private:
        friend class ConstIterator;
        Node* node_;
    };

    class ConstIterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = T;
        using difference_type = std::ptrdiff_t;
        using pointer = const T*;
        using reference = const T&;

        explicit ConstIterator(const Node* node) noexcept : node_(node) {}
        ConstIterator(const Iterator& it) noexcept : node_(it.node_) {}

        const T& operator*() const noexcept { return node_->value; }
        const T* operator->() const noexcept { return &node_->value; }

        ConstIterator& operator++() noexcept {
            node_ = node_->next;
            return *this;
        }

        ConstIterator operator++(int) noexcept {
            ConstIterator tmp(*this);
            node_ = node_->next;
            return tmp;
        }

        bool operator==(const ConstIterator& other) const noexcept { return node_ == other.node_; }
        bool operator!=(const ConstIterator& other) const noexcept { return node_ != other.node_; }

    private:
        const Node* node_;
    };

    LinkedList() noexcept : head_(nullptr), tail_(nullptr), size_(0) {}

    LinkedList(const LinkedList& other) : head_(nullptr), tail_(nullptr), size_(0) {
        try {
            for (const Node* curr = other.head_; curr != nullptr; curr = curr->next) {
                push_back(curr->value);
            }
        } catch (...) {
            clear();
            throw;
        }
    }

    LinkedList& operator=(const LinkedList& other) {
        if (this == &other) {
            return *this;
        }
        LinkedList copy(other);
        swap(copy);
        return *this;
    }

    LinkedList(LinkedList&& other) noexcept
        : head_(other.head_), tail_(other.tail_), size_(other.size_) {
        other.head_ = nullptr;
        other.tail_ = nullptr;
        other.size_ = 0;
    }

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

    ~LinkedList() noexcept {
        clear();
    }

    void swap(LinkedList& other) noexcept {
        std::swap(head_, other.head_);
        std::swap(tail_, other.tail_);
        std::swap(size_, other.size_);
    }

    void push_front(const T& value) {
        Node* node = new Node(head_, value);
        head_ = node;
        if (tail_ == nullptr) {
            tail_ = node;
        }
        ++size_;
    }

    void push_front(T&& value) {
        Node* node = new Node(head_, std::move(value));
        head_ = node;
        if (tail_ == nullptr) {
            tail_ = node;
        }
        ++size_;
    }

    void push_back(const T& value) {
        Node* node = new Node(nullptr, value);
        if (tail_ == nullptr) {
            head_ = node;
            tail_ = node;
        } else {
            tail_->next = node;
            tail_ = node;
        }
        ++size_;
    }

    void push_back(T&& value) {
        Node* node = new Node(nullptr, std::move(value));
        if (tail_ == nullptr) {
            head_ = node;
            tail_ = node;
        } else {
            tail_->next = node;
            tail_ = node;
        }
        ++size_;
    }

    template <typename... Args>
    T& emplace_back(Args&&... args) {
        Node* node = new Node(nullptr, std::forward<Args>(args)...);
        if (tail_ == nullptr) {
            head_ = node;
            tail_ = node;
        } else {
            tail_->next = node;
            tail_ = node;
        }
        ++size_;
        return node->value;
    }

    template <typename Predicate>
    T* find_if(Predicate pred) {
        for (Node* curr = head_; curr != nullptr; curr = curr->next) {
            if (pred(curr->value)) {
                return &curr->value;
            }
        }
        return nullptr;
    }

    template <typename Predicate>
    const T* find_if(Predicate pred) const {
        for (const Node* curr = head_; curr != nullptr; curr = curr->next) {
            if (pred(curr->value)) {
                return &curr->value;
            }
        }
        return nullptr;
    }

    template <typename Predicate>
    bool remove_first(Predicate pred) {
        Node* prev = nullptr;
        Node* curr = head_;
        while (curr != nullptr) {
            if (pred(curr->value)) {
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

    void clear() noexcept {
        Node* curr = head_;
        while (curr != nullptr) {
            Node* next = curr->next;
            delete curr;
            curr = next;
        }
        head_ = nullptr;
        tail_ = nullptr;
        size_ = 0;
    }

    size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }

    Iterator begin() noexcept { return Iterator(head_); }
    Iterator end() noexcept { return Iterator(nullptr); }

    ConstIterator begin() const noexcept { return ConstIterator(head_); }
    ConstIterator end() const noexcept { return ConstIterator(nullptr); }

    ConstIterator cbegin() const noexcept { return ConstIterator(head_); }
    ConstIterator cend() const noexcept { return ConstIterator(nullptr); }

private:
    Node* head_;
    Node* tail_;
    size_t size_;
};

}  // namespace ilcde::ds

#endif  // ILCDE_DS_LINKED_LIST_HPP
