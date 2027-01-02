#pragma once

// The door to saved state. What a snapshot keeps is handed out as const, and is written through write(): it marks the place
// and stores. It gives no pointer that can write, so none can be kept: the marks are taken away with every copy
// (copies.hpp), and what is written past them is lost to the next one.
//
//   write(&record->flags, record->flags | bit)    a value
//   write(at, from, bytes)                        so many bytes, wherever they lie
//
// The code printed or stitched for a script writes the script's own records without a mark for each write
// (lean::native::own_state): whoever runs it has marked all of them (PrintedScript::run, src/blocks), and no copy is taken
// while it runs. The values it writes come through this door as all others do.
//
// Foreign code gets a writable address, by its own interface (CKParameter::GetWriteDataPtr; an array's cells, rows and
// fields). That is lend(): the place is marked at that moment, and the address is good until the next copy. Nobody else
// calls it.
//
// The state lies in chunks (memory.hpp) that are aligned to their size, so the marks, a bit for every small block, are
// found from any address in one. An address that lies in none must not come here, nor one that lies behind the first
// ChunkBytes of a large thing: what is written in parts is no larger than Heap::Most, and the rest from its beginning.
//
// Printed code and stencils are compiled against this file: it is a part of an engine's name.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace reck2::state {

inline constexpr std::size_t ChunkBytes = std::size_t{1} << 20;
inline constexpr std::size_t SmallBlock = 256;  // bytes a mark stands for
inline constexpr std::size_t MarkWord = 32;     // marks in a word of them

// What a chunk begins with.
struct Marks {
    std::uint32_t words[ChunkBytes / SmallBlock / MarkWord];
    std::uint32_t rest;  // of a chunk for one large thing: something behind its first ChunkBytes was written
};

inline Marks& marks_of(const void* at) {
    return *reinterpret_cast<Marks*>(reinterpret_cast<std::uintptr_t>(at) & ~std::uintptr_t{ChunkBytes - 1});
}
inline void mark_block(Marks& marks, std::size_t block) {
    marks.words[block / MarkWord] |= std::uint32_t{1} << block % MarkWord;
}
// Of something that lies in one small block.
inline void mark(const void* at) {
    mark_block(marks_of(at), reinterpret_cast<std::uintptr_t>(at) % ChunkBytes / SmallBlock);
}
inline void mark(const void* at, std::size_t bytes) {
    if (bytes == 0)
        return;
    mark(at);
    const std::size_t begin = reinterpret_cast<std::uintptr_t>(at) % ChunkBytes;
    std::size_t block = begin / SmallBlock;
    for (const std::size_t last = (begin + bytes - 1) / SmallBlock; block < last;) [[unlikely]] {
        if (++block == ChunkBytes / SmallBlock) {
            marks_of(at).rest = 1;
            return;
        }
        mark_block(marks_of(at), block);
    }
}

inline constexpr std::size_t MostAligned = 16;  // the strictest alignment
template <typename T>
inline void write(const T* at, const std::type_identity_t<T>& value) {
    static_assert(sizeof(T) > MostAligned || sizeof(T) <= alignof(T), "can lie in two small blocks: write its words");
    if constexpr (sizeof(T) <= MostAligned)
        mark(at);
    else
        mark(at, sizeof(T));
    *const_cast<T*>(at) = value;
}
// The two may overlap.
inline void write(const void* to, const void* from, std::size_t bytes) {
    mark(to, bytes);
    std::memmove(const_cast<void*>(to), from, bytes);
}

inline void* lend(const void* at, std::size_t bytes) {
    mark(at, bytes);
    return const_cast<void*>(at);
}

}  // namespace reck2::state
