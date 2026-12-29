#pragma once

// A growing array whose elements never move: fixed-size chunks, grown only at
// the end. Unlike std::deque, whose chunk size is the library's choice (one
// element per chunk for records like ours in two of the three libraries), an
// access is two loads and the elements of a chunk lie side by side.

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

namespace reck2::program {

template <typename T>
class StableVector {
public:
    StableVector() = default;
    StableVector(StableVector&& o) noexcept
        : chunks_(std::move(o.chunks_)), size_(std::exchange(o.size_, 0)) {}
    StableVector(const StableVector& o) {
        for (std::size_t i = 0; i < o.size_; ++i)
            push_back(o[i]);
    }
    StableVector& operator=(StableVector o) noexcept {
        chunks_.swap(o.chunks_);
        std::swap(size_, o.size_);
        return *this;
    }

    std::size_t size() const { return size_; }
    T& operator[](std::size_t i) { return chunks_[i / Chunk][i % Chunk]; }
    const T& operator[](std::size_t i) const { return chunks_[i / Chunk][i % Chunk]; }

    // A new chunk already contains value-initialized elements.
    T& append() {
        if (size_ == chunks_.size() * Chunk)
            chunks_.push_back(std::make_unique<T[]>(Chunk));
        return (*this)[size_++];
    }
    T& push_back(T value) {
        T& item = append();
        item = std::move(value);
        return item;
    }

    bool operator==(const StableVector& o) const {
        if (size_ != o.size_)
            return false;
        for (std::size_t i = 0; i < size_; ++i)
            if (!((*this)[i] == o[i]))
                return false;
        return true;
    }

private:
    static constexpr std::size_t Chunk = 256;
    std::vector<std::unique_ptr<T[]>> chunks_;
    std::size_t size_ = 0;
};

// Records of one type that keep their address from add to remove; a removed
// one's place goes to a later add.
template <typename T>
class Pool {
public:
    T* add() {
        return free_.empty() ? &items_.append() : add(T{});
    }
    T* add(T value) {
        if (free_.empty())
            return &items_.push_back(std::move(value));
        T* item = free_.back();
        free_.pop_back();
        *item = std::move(value);
        return item;
    }
    void remove(T* item) {
        *item = T{};  // its contents go now
        free_.push_back(item);
    }

private:
    StableVector<T> items_;
    std::vector<T*> free_;
};

}  // namespace reck2::program
