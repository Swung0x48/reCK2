#include "reck2/state/memory.hpp"

#include <algorithm>
#include <cstring>
#include <new>
#include <stdexcept>

namespace reck2::state {

namespace {

constexpr std::align_val_t ChunkAlign{ChunkBytes};

// A place in a list of freed ones: the chunk's number and how many words the place is from its beginning. No place is 0.
constexpr unsigned WordBits = std::bit_width(ChunkBytes / 4 - 1);
std::uint32_t link(const Chunk& chunk, const void* at) {
    return chunk.number << WordBits | static_cast<std::uint32_t>((static_cast<const std::byte*>(at) - chunk.bytes()) / 4);
}

Chunk& chunk_of(const void* at) { return reinterpret_cast<Chunk&>(marks_of(at)); }

}  // namespace

Heap::~Heap() {
    for (Chunk* const c : chunks_)
        ::operator delete(c, ChunkAlign);
}

Heap::Size Heap::size_of(std::size_t bytes) {
    if (bytes <= Exact) {
        const std::size_t n = std::max<std::size_t>(bytes + 3, 4) / 4;
        return {n - 1, n * 4};
    }
    const auto doubling = static_cast<std::size_t>(std::bit_width(bytes - 1) - 1);  // above 1 << doubling, which is at least Exact
    const std::size_t step = (std::size_t{1} << doubling) / 4, n = (bytes - 1 - 4 * step) / step;
    const std::size_t list = Exact / 4 + (doubling - std::bit_width(Exact - 1)) * 4 + n;
    if (list >= Sizes)
        throw std::bad_alloc();
    return {list, (5 + n) * step};
}

Chunk& Heap::unused(std::uint32_t segments) {
    for (Chunk* const c : chunks_)
        if (c->used == 0 && c->segments == segments)
            return *c;
    if (chunks_.size() >> (32 - WordBits) != 0)
        throw std::bad_alloc();
    // Before the chunk is there: if one of these throws, nothing is lost. They copy little, a chunk being so large.
    chunks_.reserve(chunks_.size() + 1);
    segments_.reserve(segments_.size() + segments);
    auto* const c = new (::operator new(segments * ChunkBytes, ChunkAlign)) Chunk{};
    c->number = static_cast<std::uint32_t>(chunks_.size());
    c->segments = segments;
    chunks_.push_back(c);
    for (std::uint32_t n = 0; n < segments; ++n)
        segments_.push_back({c, n});
    return *c;
}

// The end of a chunk, for something that no list has a place for.
void Heap::fill(const void* at, std::uint8_t with, std::size_t bytes) {
    mark(at, bytes);
    std::memset(chunk_of(at).bytes() + reinterpret_cast<std::uintptr_t>(at) % ChunkBytes, with, bytes);
}

const void* Heap::cut(std::size_t bytes) {
    constexpr std::size_t Begin = FirstSaved * SmallBlock + MostAligned;
    if (!begun()) {
        Chunk& first = unused(1);
        constexpr std::size_t end = (Begin + sizeof(Lists) + MostAligned - 1) / MostAligned * MostAligned;
        fill(first.bytes() + Begin, 0, sizeof(Lists));
        write(&first.used, static_cast<std::uint32_t>(end));
    }
    if (bytes > ChunkBytes - Begin) {
        Chunk& c = unused(static_cast<std::uint32_t>((Begin + bytes + ChunkBytes - 1) / ChunkBytes));
        write(&c.used, static_cast<std::uint32_t>(Begin + bytes));
        return c.bytes() + Begin;
    }
    const std::size_t align = std::min(std::bit_ceil(bytes), MostAligned);
    for (Chunk* c = chunks_[lists().current];;) {
        std::size_t at = (c->used + align - 1) & ~(align - 1);
        if (bytes <= SmallBlock && at / SmallBlock != (at + bytes - 1) / SmallBlock)
            at = (at + SmallBlock - 1) & ~(SmallBlock - 1);
        if (at + bytes <= ChunkBytes) {
            write(&c->used, static_cast<std::uint32_t>(at + bytes));
            return c->bytes() + at;
        }
        c = &unused(1);
        write(&c->used, static_cast<std::uint32_t>(Begin));
        write(&lists().current, c->number);
    }
}

const void* Heap::add(std::size_t bytes) {
    const Size size = size_of(bytes);
    const void* at = nullptr;
    if (const std::uint32_t freed = begun() ? lists().free[size.list] : 0; freed != 0) {
        at = chunks_[freed >> WordBits]->bytes() + std::size_t{freed & (ChunkBytes / 4 - 1)} * 4;
        write(&lists().free[size.list], *static_cast<const std::uint32_t*>(at));
    } else {
        at = cut(size.bytes);
    }
    fill(at, 0, size.bytes);
    return at;
}

void Heap::remove(const void* at, std::size_t bytes) {
    const Size size = size_of(bytes);
    fill(at, FreedByte, size.bytes);
    write(static_cast<const std::uint32_t*>(at), lists().free[size.list]);
    write(&lists().free[size.list], link(chunk_of(at), at));
}

std::size_t Heap::segment_of(const void* at, std::size_t offset) const {
    const Chunk& chunk = chunk_of(at);
    const auto first = std::ranges::find_if(segments_, [&](const Segment& s) { return s.chunk == &chunk; });
    return static_cast<std::size_t>(first - segments_.begin()) + (reinterpret_cast<std::uintptr_t>(at) % ChunkBytes + offset) / ChunkBytes;
}

std::size_t Heap::used() const {
    std::size_t bytes = 0;
    for (const Chunk* const c : chunks_)
        bytes += c->used;
    return bytes;
}

}  // namespace reck2::state
