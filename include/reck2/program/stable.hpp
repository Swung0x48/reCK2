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

    void push_back(T value) {
        if (size_ == chunks_.size() * Chunk)
            chunks_.push_back(std::make_unique<T[]>(Chunk));
        (*this)[size_++] = std::move(value);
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

}  // namespace reck2::program
