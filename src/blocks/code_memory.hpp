#pragma once

// Memory for machine code. It lies below 2 GB, so that code takes any address in it as 32 bits, and is either written or run.

#include <cstddef>

namespace reck2::blocks {

class CodeMemory {
public:
    CodeMemory();
    ~CodeMemory();
    CodeMemory(const CodeMemory&) = delete;
    CodeMemory& operator=(const CodeMemory&) = delete;

    // Whole pages, zero, to be written; null: there are none left.
    std::byte* take(std::size_t bytes);
    // From here on these pages of it are run and no longer written. False: the system does not allow that.
    static bool seal(std::byte* pages, std::size_t bytes);

private:
    std::byte* first_ = nullptr;
    std::size_t used_ = 0;
};

}  // namespace reck2::blocks
