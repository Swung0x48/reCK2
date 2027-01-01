#pragma once

// The memory of one world. A Heap hands out places in chunks of a fixed size, aligned to it, from the language's own
// aligned allocation. A chunk is never moved or given back while the heap lives, so an address stays good.
//
// - What a heap is for is said once, with its Area. Only a Changing one is saved (copies.hpp).
// - A place is cut off the end of the last chunk, or is one that was freed: there is a list of those for every size. Both,
//   the ends and the lists, lie in the chunks themselves, behind the marks. So a copy that is put back rewinds the heap with
//   what lies in it: what was taken since has never been taken. Only the list of chunks is outside, and only grows.
// - A thing that fits into a small block lies in one, so one mark is enough for it.
// - Something larger than a chunk gets one of its own, of several chunks' size. Its marks are found from its beginning only.
//
// Memory that goes is filled with a pattern: an address somebody kept past that does not read as what was there.

#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "reck2/state/mark.hpp"

namespace reck2::state {

enum class Area : std::uint8_t {
    Constant,  // never changes while a snapshot of the world is good
    Changing,  // the state
    Derived,   // can be made again, or is somebody else's to keep
};

inline constexpr std::uint8_t FreedByte = 0xDD;

struct Chunk {
    Marks marks;
    std::uint32_t number;  // in its heap
    std::uint32_t segments;  // how many ChunkBytes it has
    std::uint32_t unused[SmallBlock / 4 - (sizeof(Marks) + 8) % SmallBlock / 4];
    // From here on, at the beginning of a small block, it is saved.
    std::uint32_t used;  // bytes from the chunk's beginning; 0: nobody uses it

    std::byte* bytes() { return reinterpret_cast<std::byte*>(this); }
    const std::byte* bytes() const { return reinterpret_cast<const std::byte*>(this); }
};
inline constexpr std::size_t FirstSaved = offsetof(Chunk, used) / SmallBlock;  // the small block
static_assert(offsetof(Chunk, used) % SmallBlock == 0);

class Heap {
public:
    explicit Heap(Area area) : area_(area) {}
    ~Heap();
    Heap(const Heap&) = delete;
    Heap& operator=(const Heap&) = delete;

    // All zero, aligned as an object of that size may need it, to 16 bytes at most. What goes there is written by write(),
    // and if it is more than Most, from its beginning only.
    const void* add(std::size_t bytes);
    void remove(const void* at, std::size_t bytes);

    Area area() const { return area_; }
    // The most for which every address in it leads to its marks.
    static constexpr std::size_t Most = ChunkBytes / 2;

    // For copies. A segment is ChunkBytes of a chunk.
    struct Segment {
        Chunk* chunk;
        std::uint32_t number;  // in the chunk
        std::byte* bytes() const { return chunk->bytes() + number * ChunkBytes; }
    };
    const std::vector<Segment>& segments() const { return segments_; }
    std::size_t segment_of(const void* at, std::size_t offset = 0) const;  // `at`: in the first one of its chunk
    std::size_t used() const;

private:
    static constexpr std::size_t Exact = 256;  // up to here every multiple of 4 is a size, above there are four to a doubling
    static constexpr std::size_t Sizes = Exact / 4 + 4 * 23;  // up to 2 GB, so Chunk::used can count it
    struct Lists {
        std::uint32_t current;      // the chunk that is cut from
        std::uint32_t free[Sizes];  // the place freed last, as link() says it; each names the next one. 0: none
    };
    struct Size {
        std::size_t list, bytes;
    };
    static Size size_of(std::size_t bytes);

    // Chunk 0 has the lists. It can be there and unused: a copy from before the heap's first use was put back.
    bool begun() const { return !chunks_.empty() && chunks_[0]->used != 0; }
    const Lists& lists() const { return *reinterpret_cast<const Lists*>(chunks_[0]->bytes() + FirstSaved * SmallBlock + 16); }
    Chunk& unused(std::uint32_t segments);
    const void* cut(std::size_t bytes);
    void fill(const void* at, std::uint8_t with, std::size_t bytes);

    Area area_;
    std::vector<Chunk*> chunks_;
    std::vector<Segment> segments_;
};

}  // namespace reck2::state
