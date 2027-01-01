#pragma once

// Copies of a heap's state (memory.hpp), put back in place. A copy is a table that says for every small block where its
// content is. Contents never change once they are in one, and copies share them: taking one copies the marked small blocks
// and takes over the rest from the last one; putting one back writes the marked small blocks, and those for which its table
// and the last one's differ.
//
// The table is a tree of three levels, and a node of it has the size of a small block too: a root names 64 nodes, each of
// which names 64 contents, and so a segment of a chunk has one root. Everything is a cell of one pool, with its count of users.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "reck2/state/memory.hpp"

namespace reck2::state {

class Cells {
public:
    using Number = std::uint32_t;  // 0: none
    static constexpr std::size_t Width = SmallBlock / sizeof(Number);
    static_assert(Width * Width * SmallBlock == ChunkBytes);

    std::byte* at(Number n) { return slabs_[n / PerSlab]->bytes + n % PerSlab * SmallBlock; }
    const std::byte* at(Number n) const { return slabs_[n / PerSlab]->bytes + n % PerSlab * SmallBlock; }
    Number* node(Number n) { return reinterpret_cast<Number*>(at(n)); }
    const Number* node(Number n) const { return reinterpret_cast<const Number*>(at(n)); }

    Number add();  // with one user
    void use(Number n) { ++users_[n]; }
    std::uint32_t users(Number n) const { return users_[n]; }
    // `level`: 0 a content, 1 a node of contents, 2 a root.
    void drop(Number n, int level);
    std::size_t bytes() const { return (users_.size() - free_.size()) * SmallBlock; }

private:
    static constexpr std::size_t PerSlab = 256;
    struct alignas(64) Slab {
        std::byte bytes[PerSlab * SmallBlock];
    };
    std::vector<std::unique_ptr<Slab>> slabs_;
    std::vector<std::uint32_t> users_;
    std::vector<Number> free_;
};

// One copy of one heap.
class Copy {
public:
    Copy() = default;
    Copy(const Copy& o) : cells_(o.cells_), roots_(o.roots_) {
        for (const Cells::Number n : roots_)
            if (n != 0)
                cells_->use(n);
    }
    Copy(Copy&& o) noexcept = default;
    Copy& operator=(Copy o) noexcept {
        std::swap(cells_, o.cells_);
        std::swap(roots_, o.roots_);
        return *this;
    }
    ~Copy() { clear(); }
    void clear();

    // What was at `at` + offset then; `at` begins something, or lies in something of Heap::Most at most.
    void read(const Heap& heap, const void* at, std::size_t offset, void* to, std::size_t bytes) const;
    // Whether both have the same contents, by their tables alone. Equal ones can lie in two places.
    bool shares(const Copy& o) const { return cells_ == o.cells_ && roots_ == o.roots_; }
    std::size_t bytes() const;  // of state, shared or not

private:
    friend class Copies;
    std::shared_ptr<Cells> cells_;
    std::vector<Cells::Number> roots_;  // by segment; 0: nobody used it
};

// The last copy of a heap, and the way between it and the heap.
class Copies {
public:
    Copies(const Heap& heap, std::shared_ptr<Cells> cells) : heap_(heap) { last_.cells_ = std::move(cells); }

    const Copy& last() const { return last_; }
    // `known`: the last copy and the marks since tell everything. Else every small block is compared. Takes the marks away.
    void take(bool known);
    // Calls f(const std::byte*) for each small block before it gets other bytes, or may.
    template <typename F>
    void put_back(const Copy& from, bool known, const F& before) {
        ways_.clear();
        find(from, known);
        for (const Way& w : ways_)
            before(static_cast<const std::byte*>(w.to));
        write(from);
    }
    // The first byte in use that is not as in the last copy, in a small block without a mark; null: none.
    const std::byte* unmarked() const;

private:
    struct Way {
        std::byte* to;
        Cells::Number content;
    };
    void set(Cells::Number& root, std::size_t block, Cells::Number content);
    void find(const Copy& from, bool known);
    void write(const Copy& from);
    template <typename F>
    void each_marked(const Heap::Segment& segment, const F& f) const;
    void clear_marks();

    const Heap& heap_;
    Copy last_;
    std::vector<Way> ways_;  // room
};

}  // namespace reck2::state
