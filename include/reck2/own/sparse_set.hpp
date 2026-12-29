#pragma once

// A bit per member, then a bit per nonempty word, up to a single word.
// Child masks already have leaves in the record. Their sets start one level up.

#include <bit>
#include <cstdint>
#include <vector>

namespace reck2::own {

class SparseSet {
public:
    explicit SparseSet(std::size_t count = 0) {
        while (count) {
            count = (count - 1) / Width + 1;
            levels_.emplace_back(count);
            if (count == 1)
                break;
        }
    }

    static constexpr std::uint32_t Width = 64;
    static constexpr std::uint64_t bit(std::uint32_t n) { return std::uint64_t{1} << (n % Width); }

    bool empty() const { return levels_.empty() || !levels_.back()[0]; }
    bool has(std::uint32_t n) const { return (levels_[0][n / Width] & bit(n)) != 0; }

    void set(std::uint32_t n, bool on) {
        auto& word = levels_[0][n / Width];
        put(n / Width, on ? word | bit(n) : word & ~bit(n));
    }

    void put(std::uint32_t n, std::uint64_t word) {
        for (std::size_t level = 0;;) {
            auto& old = levels_[level][n];
            const bool changed = (old == 0) != (word == 0);
            old = word;
            if (!changed || ++level == levels_.size())
                return;
            const auto above = levels_[level][n / Width];
            word = word ? above | bit(n) : above & ~bit(n);
            n /= Width;
        }
    }

    // The lowest member of a nonempty set.
    std::uint32_t first() const {
        std::uint32_t n = 0;
        for (auto it = levels_.rbegin(); it != levels_.rend(); ++it)
            n = n * Width + static_cast<std::uint32_t>(std::countr_zero((*it)[n]));
        return n;
    }

    template <class F>
    void each(const F& f, bool reverse = false) const {
        if (!levels_.empty())
            visit(levels_.size() - 1, 0, reverse, f);
    }

    void clear() {
        if (!empty())
            each([this](std::uint32_t n) { set(n, false); });
    }

private:
    template <class F>
    void visit(std::size_t level, std::uint32_t word, bool reverse, const F& f) const {
        for (auto bits = levels_[level][word]; bits;) {
            const auto i = static_cast<std::uint32_t>(reverse ? 63 - std::countl_zero(bits) : std::countr_zero(bits));
            bits &= ~bit(i);
            const auto n = word * Width + i;
            if (level)
                visit(level - 1, n, reverse, f);
            else
                f(n);
        }
    }

    std::vector<std::vector<std::uint64_t>> levels_;
};

}  // namespace reck2::own
