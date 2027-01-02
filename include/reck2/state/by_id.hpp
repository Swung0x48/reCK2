#pragma once

// A T for each number, in a world's memory (memory.hpp): for what there is one of for an object's CK_ID. All bytes are 0
// until they are written. A T stays where it is, whatever came and goes, so its address can be kept as long as the list
// lives. An object made again under its number finds there what a copy that was put back has of it.

#include <cstddef>
#include <cstdint>

#include "reck2/state/memory.hpp"

namespace reck2::state {

template <typename T>
class ById {
public:
    explicit ById(Heap& heap) : heap_(heap), head_(static_cast<const Head*>(heap.add(sizeof(Head)))) {}
    ~ById() {
        for (std::uint32_t i = 0; i < head_->pages; ++i)
            if (head_->at[i])
                heap_.remove(head_->at[i], sizeof(Page));
        if (head_->at)
            heap_.remove(head_->at, head_->pages * sizeof(const Page*));
        heap_.remove(head_, sizeof(Head));
    }
    ById(const ById&) = delete;
    ById& operator=(const ById&) = delete;

    // Null: nobody has written there.
    const T* find(std::uint32_t id) const {
        const Page* const page = id / PerPage < head_->pages ? head_->at[id / PerPage] : nullptr;
        return page ? &page->all[id % PerPage] : nullptr;
    }
    // The place, to be written through write().
    const T* at(std::uint32_t id) {
        if (const T* const there = find(id))
            return there;
        if (id / PerPage >= head_->pages)
            reach(id / PerPage + 1);
        const auto* const page = static_cast<const Page*>(heap_.add(sizeof(Page)));
        write(&head_->at[id / PerPage], page);
        return &page->all[id % PerPage];
    }

    // Calls f(number, const T&) for those of each page that somebody wrote in.
    template <typename F>
    void each(const F& f) const {
        for (std::uint32_t i = 0; i < head_->pages; ++i)
            for (std::uint32_t n = 0; head_->at[i] && n < PerPage; ++n)
                f(i * PerPage + n, head_->at[i]->all[n]);
    }

private:
    static constexpr std::uint32_t PerPage = SmallBlock / sizeof(T);
    struct Page {
        T all[PerPage];
    };
    struct Head {
        const Page* const* at;
        std::uint32_t pages;
    };

    void reach(std::uint32_t pages) {
        pages = pages > 2 * head_->pages ? pages : 2 * head_->pages;
        const auto* const made = static_cast<const Page* const*>(heap_.add(pages * sizeof(const Page*)));
        if (head_->at) {
            write(made, head_->at, head_->pages * sizeof(const Page*));
            heap_.remove(head_->at, head_->pages * sizeof(const Page*));
        }
        write(&head_->at, made);
        write(&head_->pages, pages);
    }

    Heap& heap_;
    const Head* const head_;
};

}  // namespace reck2::state
