#pragma once

// A list in a world's memory (memory.hpp). What its owner keeps is one address that never changes; the length, where the
// entries are and the entries are saved state, so a copy that is put back brings the list back as it was. The entries can
// only be read, and are changed by the functions here; lend() is for an interface that has to give them out.

#include <cstddef>
#include <cstdint>
#include <span>

#include "reck2/state/memory.hpp"

namespace reck2::state {

template <typename T>
class List {
public:
    explicit List(Heap& heap) : heap_(heap), head_(static_cast<const Head*>(heap.add(sizeof(Head)))) {}
    ~List() {
        clear();
        heap_.remove(head_, sizeof(Head));
    }
    List(const List&) = delete;
    List& operator=(const List&) = delete;

    int size() const { return head_->size; }
    int room() const { return head_->room; }
    const T& operator[](int i) const { return head_->at[i]; }
    const T* begin() const { return head_->at; }
    const T* end() const { return head_->at + head_->size; }
    // The entries, to write them: state::lend.
    T* lend() { return static_cast<T*>(state::lend(head_->at, bytes(head_->size))); }

    void set(int i, const T& value) { put(i, {&value, 1}); }
    void assign(std::span<const T> values) {
        clear();
        reserve(static_cast<int>(values.size()));
        put(0, values);
        write(&head_->size, static_cast<std::int32_t>(values.size()));
    }
    void push_back(const T& value) { insert(head_->size, value); }
    void insert(int i, const T& value) {
        const T added = value;
        if (head_->size == head_->room)
            reserve(head_->size < 4 ? 4 : 2 * head_->size);
        put(i + 1, {head_->at + i, static_cast<std::size_t>(head_->size - i)});
        put(i, {&added, 1});
        write(&head_->size, head_->size + 1);
    }
    void erase(int i) {
        put(i, {head_->at + i + 1, static_cast<std::size_t>(head_->size - i - 1)});
        write(&head_->size, head_->size - 1);
    }
    void clear() {
        if (head_->at)
            heap_.remove(head_->at, bytes(head_->room));
        write(&head_->at, nullptr);
        write(&head_->size, 0);
        write(&head_->room, 0);
    }
    void reserve(int room) {
        if (room <= head_->room)
            return;
        const T* const made = static_cast<const T*>(heap_.add(bytes(room)));
        const std::size_t used = bytes(head_->size);
        if (used)
            write(made, head_->at, used);
        if (head_->at)
            heap_.remove(head_->at, bytes(head_->room));
        write(&head_->at, made);
        write(&head_->room, room);
    }

private:
    struct Head {
        const T* at;
        std::int32_t size, room;
    };

    static std::size_t bytes(int count) { return static_cast<std::size_t>(count) * sizeof(T); }

    // The marks of something large are found from its beginning alone.
    void put(int i, std::span<const T> values) {
        if (values.empty())
            return;
        if (bytes(head_->room) > Heap::Most) [[unlikely]]
            mark(head_->at, bytes(i) + values.size_bytes());
        else
            mark(head_->at + i, values.size_bytes());
        std::memmove(const_cast<T*>(head_->at + i), values.data(), values.size_bytes());
    }

    Heap& heap_;
    const Head* const head_;
};

}  // namespace reck2::state
