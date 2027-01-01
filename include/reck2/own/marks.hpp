#pragma once

// Which memory of the scripts' state was written since a snapshot last looked (snapshot.hpp): a bit for every grain of
// it, found from the address by arithmetic. State is handed out as const, and write() is the one way to get a pointer that
// can write: it marks first. Such a pointer is for use on the spot. A copy takes only what is marked, so a write that
// goes around this is lost; the complete copy of a test finds it (src/snapshot/whole.cpp).
//
// Two places that lie Reach apart share their bit. The other one is then looked at for nothing, which is slower and never
// wrong; so is a mark without a write.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <span>
#include <vector>

namespace reck2::own {

class Marks {
public:
    static constexpr std::size_t Grain = 256;  // bytes a bit stands for
    static constexpr std::size_t Words = 1024;
    static constexpr std::size_t Reach = Words * 64 * Grain;
    // Of an object whose bytes lie in an allocation of their own, which another size moves, the bit is its own.
    static constexpr std::size_t ObjectGrain = 64;
    static constexpr std::size_t ObjectWords = 256;

    // The bits of one word.
    struct Place {
        std::uint32_t word;
        std::uint64_t bits;
    };
    // Calls f(Place) for the memory at `at`, at least once.
    template <typename F>
    static void places(const void* at, std::size_t bytes, const F& f) {
        const auto first = reinterpret_cast<std::uintptr_t>(at);
        std::uintptr_t g = first / Grain;
        f(place(g, Words));
        for (const std::uintptr_t end = (first + bytes + Grain - 1) / Grain; ++g < end;) [[unlikely]]
            f(place(g, Words));
    }
    static Place object_place(const void* object) {
        return place(reinterpret_cast<std::uintptr_t>(object) / ObjectGrain, ObjectWords);
    }

    template <typename T>
    T* write(const T* at, std::size_t bytes = sizeof(T)) {
        add(at, bytes);
        return const_cast<T*>(at);
    }
    void add(const void* at, std::size_t bytes) {
        if (!all_)
            places(at, bytes, [this](Place p) { memory_[p.word] |= p.bits; });
    }
    void add_object(const void* object) {
        const Place p = object_place(object);
        if (!all_)
            objects_[p.word] |= p.bits;
    }
    // What places() and object_place() gave.
    void add(std::span<const Place> memory, std::span<const Place> objects) {
        for (const Place& p : memory)
            memory_[p.word] |= p.bits;
        for (const Place& p : objects)
            objects_[p.word] |= p.bits;
    }
    // Anything can have been written.
    void add_all() { all_ = true; }

    bool all() const { return all_; }
    std::span<const std::uint64_t> memory() const { return memory_; }
    std::span<const std::uint64_t> objects() const { return objects_; }
    // None is left. Gives the number of this time: as long as cleared() is that, nobody else has taken marks away.
    std::uint64_t clear() {
        memory_.fill(0);
        objects_.fill(0);
        all_ = false;
        return ++cleared_;
    }
    std::uint64_t cleared() const { return cleared_; }

private:
    static Place place(std::uintptr_t n, std::size_t words) {
        return {static_cast<std::uint32_t>(n / 64 % words), std::uint64_t{1} << n % 64};
    }

    bool all_ = true;  // also until the first snapshot: a world without any marks nothing
    std::uint64_t cleared_ = 0;
    std::array<std::uint64_t, Words> memory_{};
    std::array<std::uint64_t, ObjectWords> objects_{};
};

// The way back: from the marks to the parts of a copy they are of. Made once for a layout (snapshot.hpp).
class MarkedParts {
public:
    void add(Marks::Place at, std::uint32_t part) { all_.push_back({at, part}); }
    void add(const void* at, std::size_t bytes, std::uint32_t part) {
        Marks::places(at, bytes, [&](Marks::Place p) { add(p, part); });
    }
    // After the last one. `words`: of the marks, Marks::Words or Marks::ObjectWords.
    void finish(std::size_t words) {
        std::ranges::stable_sort(all_, {}, [](const Entry& e) { return e.at.word; });
        begin_.assign(words + 1, 0);
        for (const Entry& e : all_)
            ++begin_[e.at.word + 1];
        std::partial_sum(begin_.begin(), begin_.end(), begin_.begin());
    }
    // Calls f(part) for those that are marked, some more than once.
    template <typename F>
    void each(std::span<const std::uint64_t> marks, const F& f) const {
        for (std::size_t w = 0; w < marks.size(); ++w)
            if (const std::uint64_t bits = marks[w]; bits != 0) [[unlikely]]
                for (std::uint32_t i = begin_[w]; i < begin_[w + 1]; ++i)
                    if (all_[i].at.bits & bits)
                        f(all_[i].part);
    }

private:
    struct Entry {
        Marks::Place at;
        std::uint32_t part;
    };
    std::vector<Entry> all_;            // by word
    std::vector<std::uint32_t> begin_;  // of each word in it
};

}  // namespace reck2::own
