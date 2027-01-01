#pragma once

// A parameter's value: its bytes in CK's layout and the one state bit beside them. Both lie in the world's memory
// (state/memory.hpp), the bytes in a place of their own.
//
// - A value whose size its type fixes keeps its place from its birth to its end, whatever happens to the scripts around it:
//   compiled code and block kernels keep its address.
// - A string, or whatever else has a size of its own, has a place only as long as the size stays. Its value says where.
// - One that is an address, or owns memory, is not saved, and neither is where it lies: what it leads to is somebody else's
//   to keep. So saved memory has no address in it that leads out of it.

#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include "reck2/program/flags.hpp"
#include "reck2/state/mark.hpp"

namespace reck2::own {

// What a type says of its values.
enum class ValueKind : std::uint8_t {
    Fixed,    // their size
    Sized,    // plain bytes, as many as somebody gives it
    Address,  // they are or hold an address, or own memory
};

struct ParamValue {
    const std::uint8_t* at = nullptr;  // none for size 0
    std::int32_t size = 0;
    std::uint32_t word = 0;  // the state bits of its flag word (program::object_flags::state_mask), and its kind

    ValueKind kind() const { return static_cast<ValueKind>(word & KindMask); }
    std::uint32_t bits() const { return word & ~KindMask; }
    void set_bits(std::uint32_t bits) const { state::write(&word, bits | (word & KindMask)); }
    void set_kind(ValueKind kind) const { state::write(&word, bits() | static_cast<std::uint32_t>(kind)); }

    const std::uint8_t* data() const { return at; }  // CKParameter's buffer
    std::span<const std::uint8_t> bytes() const { return {at, static_cast<std::size_t>(size)}; }
    void write(const void* from) const {
        if (at)
            state::write(at, from, static_cast<std::size_t>(size));
    }
    // For foreign code (state/mark.hpp).
    void* lend() const { return at ? state::lend(at, static_cast<std::size_t>(size)) : nullptr; }

private:
    static constexpr std::uint32_t KindMask = 3;
    static_assert((program::object_flags::state_mask(program::Kind::Param) & KindMask) == 0);
};

static_assert(std::is_trivially_copyable_v<ParamValue>);

}  // namespace reck2::own
