#pragma once

// A parameter's value: its bytes in CK's layout and the one state bit beside them. Every value has an allocation of its
// own, which stays where it is until the size changes: blocks keep the pointer across calls (GetWriteDataPtr).

#include <algorithm>
#include <cstdint>
#include <memory>
#include <span>

namespace reck2::own {

struct ParamValue {
    std::unique_ptr<std::uint8_t[]> data;  // CKParameter's buffer; none for size 0
    std::int32_t size = 0;
    std::uint32_t bits = 0;  // the state bits of its flag word (program::object_flags::state_mask)

    std::span<std::uint8_t> bytes() const { return {data.get(), static_cast<std::size_t>(size)}; }

    // Another size gives new bytes, all zero; the same size keeps them.
    void resize(std::int32_t bytes) {
        if (bytes == size)
            return;
        size = bytes;
        data = bytes > 0 ? std::make_unique<std::uint8_t[]>(static_cast<std::size_t>(bytes)) : nullptr;
    }
    void assign(std::span<const std::uint8_t> from) {
        resize(static_cast<std::int32_t>(from.size()));
        std::copy(from.begin(), from.end(), data.get());
    }
};

}  // namespace reck2::own
