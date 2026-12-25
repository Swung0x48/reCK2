#pragma once

// The two sorts CK uses on behaviour lists. The order of equal keys is part of
// the program:
//
// - ck_qsort: XArray::Sort, which is VxMath's XSort (VxMath/include/XSort.h).
//   Unstable. Used for a graph's sub-behaviours (CKBehavior::AddSubBehavior,
//   SortSubs) and the active objects (CKBehaviorManager::SortObjects).
// - bubble_sort: XArray::BubbleSort (VxMath/include/XArray.h). Stable. Used for
//   an object's scripts (CKBeObject::SortScripts).
//
// `compare(a, b)` returns an int like a qsort comparison: negative, zero or
// positive.
//
// The build option RECK2_SORT points ck_qsort at one of the rows of SortOptions
// (graph-bytecode.md section 4). The default, "original", is XSort: the retail
// CK2.dll calls qsort from the system MSVCRT.dll, and that qsort gave the same
// permutations on random arrays with ties (graph-bytecode.md section 9).

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace reck2::program {

namespace detail {

// VxMath's XSort. sort.cpp alone includes its header, whose macros stay there.
void x_sort(void* base, std::size_t count, std::size_t width, int (*compare)(const void*, const void*));

}  // namespace detail

// XArray::BubbleSort, step for step: passes from the end towards it1, swapping
// neighbours that compare below zero; stops after a pass without a swap.
template <typename T, typename Compare>
void bubble_sort(std::vector<T>& a, Compare compare) {
    if (a.size() <= 1)
        return;
    bool noswap = true;
    for (std::size_t it1 = 1; it1 < a.size(); ++it1) {
        for (std::size_t it2 = a.size() - 1; it2 >= it1; --it2) {
            if (compare(a[it2], a[it2 - 1]) < 0) {
                std::swap(a[it2], a[it2 - 1]);
                noswap = false;
            }
        }
        if (noswap)
            break;
        noswap = true;
    }
}

// The values of the build option RECK2_SORT. Adding a value means adding one
// row here (and its name to RECK2_SORT_VALUES in CMakeLists.txt).
enum class SortAlgorithm : std::uint8_t { XSort, BubbleSort };

struct SortOption {
    std::string_view name;
    SortAlgorithm algorithm;
};

inline constexpr SortOption SortOptions[] = {
    // The original game's order: equal priorities swap on every sort.
    {"original", SortAlgorithm::XSort},
    // Equal keys keep the order they had before the sort. bubble_sort rather
    // than std::stable_sort: priority_sort wraps on extreme priorities, and only
    // a fixed algorithm gives every platform the same order for such a compare.
    {"stable", SortAlgorithm::BubbleSort},
};

namespace detail {

constexpr std::size_t sort_option_index(std::string_view name) {
    std::size_t i = 0;
    while (i < std::size(SortOptions) && SortOptions[i].name != name)
        ++i;
    return i;
}

#ifndef RECK2_SORT
#error "RECK2_SORT is not defined; the reck2 CMake target defines it"
#endif
// The only place that reads the build option.
inline constexpr std::size_t SelectedSort = sort_option_index(RECK2_SORT);
static_assert(SelectedSort < std::size(SortOptions), "RECK2_SORT names no row of SortOptions");

}  // namespace detail

// The sort for the places where CK sorts with XArray::Sort (its unstable
// quicksort), as chosen by RECK2_SORT. `key_of(element)` is asked once for each
// element, before the sort; `compare` sees two keys. XSort takes a plain
// function, so `compare` holds nothing: what it needs is in the key.
template <typename T, typename KeyOf, typename Compare>
void ck_qsort(std::vector<T>& a, KeyOf key_of, Compare) {
    struct Item {
        decltype(key_of(a[0])) key;
        T element;
    };
    static_assert(std::is_trivially_copyable_v<Item>, "XSort moves bytes");
    static_assert(std::is_empty_v<Compare>, "the comparison holds nothing");

    std::vector<Item> items;
    items.reserve(a.size());
    for (const T& element : a)
        items.push_back({key_of(element), element});

    constexpr SortAlgorithm algorithm = SortOptions[detail::SelectedSort].algorithm;
    if constexpr (algorithm == SortAlgorithm::XSort)
        detail::x_sort(items.data(), items.size(), sizeof(Item), [](const void* x, const void* y) -> int {
            return Compare{}(static_cast<const Item*>(x)->key, static_cast<const Item*>(y)->key);
        });
    else
        bubble_sort(items, [](const Item& x, const Item& y) -> int { return Compare{}(x.key, y.key); });

    for (std::size_t i = 0; i < a.size(); ++i)
        a[i] = items[i].element;
}

// The name of the RECK2_SORT value this library was built with.
constexpr std::string_view sort_option_name() {
    return SortOptions[detail::SelectedSort].name;
}

}  // namespace reck2::program
