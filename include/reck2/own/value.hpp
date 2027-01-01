#pragma once

// A parameter's value: its bytes in CK's layout and the one state bit beside them.
//
// - A value whose size its type fixes lies in an arena from its birth to its end and never moves, whatever happens to
//   the scripts around it: compiled code and block kernels keep its address.
// - A string, a value whose type owns memory and one that is itself an address have an allocation of their own, which
//   stays only as long as the size does. So an arena holds no address, and copying its chunks in place saves and
//   restores every value in it.
//
// Memory that goes is filled with a pattern (blocks.hpp).

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "reck2/own/blocks.hpp"

namespace reck2::own {

// What a type says of its values.
enum class ValueKind : std::uint8_t {
    Fixed,    // their size: the value lies in an arena
    Sized,    // plain bytes, as many as somebody gives it
    Address,  // they are or hold an address, or own memory
};

// Values side by side in the order they were made, in chunks that stay. A place goes to a later value of its size.
class ValueArena {
public:
    std::uint8_t* add(std::size_t bytes);  // all zero; aligned as an object of that size may need it
    void remove(std::uint8_t* at, std::size_t bytes);
    std::size_t values() const { return values_; }
    // Calls f(std::span<std::byte>) with the part in use of each chunk.
    template <typename F>
    void each_chunk(const F& f) const {
        for (const Chunk& c : chunks_)
            f(std::span(c.memory.get(), c.used));
    }

private:
    static constexpr std::size_t ChunkBytes = 16 * 1024;

    struct Chunk {
        std::unique_ptr<std::byte[]> memory;
        std::size_t room = 0;
        std::size_t used = 0;
    };
    std::vector<Chunk> chunks_;  // only the last one has room
    std::size_t values_ = 0;
    struct Free {
        std::size_t bytes;
        std::vector<std::uint8_t*> places;
    };
    std::vector<Free> free_;  // few sizes
};

struct ReleaseValue {
    std::shared_ptr<ValueArena> arena;  // null: an allocation of its own
    std::size_t bytes = 0;
    void operator()(std::uint8_t* at) const;
};

// Its bytes are written through Nodes, which marks them (marks.hpp).
struct ParamValue {
private:
    std::unique_ptr<std::uint8_t[], ReleaseValue> data_;  // first: read together with the size

public:
    std::int32_t size = 0;
    ValueKind kind = ValueKind::Sized;
    bool owed = false;                  // a countdown of a script that sleeps: it is behind (sleepers.hpp)
    bool wired = false;                 // some block's code has read it by address: it is never owed
    std::uint32_t bits = 0;             // the state bits of its flag word (program::object_flags::state_mask)
    std::shared_ptr<ValueArena> arena;  // where its bytes go; null: each time an allocation of its own

    const std::uint8_t* data() const { return data_.get(); }  // CKParameter's buffer; none for size 0
    std::span<const std::uint8_t> bytes() const { return {data(), static_cast<std::size_t>(size)}; }

private:
    friend class Nodes;

    void resize(std::int32_t bytes);
    void assign(std::span<const std::uint8_t> from) {
        resize(static_cast<std::int32_t>(from.size()));
        std::copy(from.begin(), from.end(), data_.get());
    }
};

}  // namespace reck2::own
