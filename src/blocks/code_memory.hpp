#pragma once

// Memory for machine code. On x86 it lies below 2 GB, so that code takes any address in it as 32 bits. It is either written or run.

#include <cstddef>

namespace reck2::blocks {

class CodeMemory {
public:
    CodeMemory();
    ~CodeMemory();
    CodeMemory(const CodeMemory&) = delete;
    CodeMemory& operator=(const CodeMemory&) = delete;

    // Whole pages to be written by this thread before it does anything else. Null when there are none left.
    std::byte* take(std::size_t bytes);
    std::size_t remaining() const;
    void discard(std::byte* from);  // to the end, whole pages, after seal: nobody runs them
    // These pages of it, of `Page` bytes, are data: never run, and written for as long as they are there.
    static bool data(std::byte* pages, std::size_t bytes);
    // From here on these pages of it are run and no longer written. False: the system does not allow that.
    static bool seal(std::byte* pages, std::size_t bytes);

private:
    std::byte* first_ = nullptr;
    std::size_t used_ = 0;
};

}  // namespace reck2::blocks
