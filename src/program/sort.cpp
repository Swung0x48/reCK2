#include "reck2/program/sort.hpp"

#include <XSort.h>

namespace reck2::program::detail {

void x_sort(void* base, std::size_t count, std::size_t width, int (*compare)(const void*, const void*)) {
    XSort(base, count, width, compare);
}

}  // namespace reck2::program::detail
