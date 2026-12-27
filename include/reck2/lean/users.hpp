#pragma once

// Who uses what, asked by the thing that is used. Filled at one go and seldom asked: the pairs lie in one table, so
// adding one allocates nothing and the end of all has nothing to walk.

#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>
#include <vector>

namespace reck2::lean {

template <typename Used, typename User>  // Used: a number or an address
class Users {
public:
    void add(Used used, User* user) {
        if (2 * (count_ + 1) > pairs_.size())
            grow();
        put({used, user});
        ++count_;
    }
    // One pair; none: nothing happens.
    void remove(Used used, User* user) {
        std::size_t gap = first(used);
        while (at(gap) && !(at(gap)->used == used && at(gap)->user == user))
            gap = after(gap);
        if (!at(gap))
            return;
        for (std::size_t i = after(gap); at(i); i = after(i))  // those behind it that are found past the gap close it
            if (((i - first(at(i)->used)) & last()) >= ((i - gap) & last()))
                pairs_[std::exchange(gap, i)] = pairs_[i];
        pairs_[gap] = {};
        --count_;
    }
    // Calls f(User&) for each in the order they came; f adds and removes none.
    template <typename F>
    void each(Used used, const F& f) const {
        for (std::size_t i = first(used); at(i); i = after(i))
            if (at(i)->used == used)
                f(*at(i)->user);
    }
    // The first of them; none: nullptr.
    User* find(Used used) const {
        for (std::size_t i = first(used); at(i); i = after(i))
            if (at(i)->used == used)
                return at(i)->user;
        return nullptr;
    }

private:
    struct Pair {
        Used used{};
        User* user = nullptr;  // null: a free place
    };

    const Pair* at(std::size_t i) const { return i < pairs_.size() && pairs_[i].user ? &pairs_[i] : nullptr; }
    std::size_t last() const { return pairs_.size() - 1; }
    std::size_t after(std::size_t i) const { return (i + 1) & last(); }
    std::size_t first(Used used) const {
        if (pairs_.empty())
            return 0;
        std::uint64_t n;
        if constexpr (std::is_pointer_v<Used>)
            n = reinterpret_cast<std::uintptr_t>(used);
        else
            n = used;
        return static_cast<std::size_t>(n * 0x9e3779b97f4a7c15u >> (64 - std::countr_zero(pairs_.size())));
    }

    void put(const Pair& pair) {
        std::size_t i = first(pair.used);
        while (at(i))
            i = after(i);
        pairs_[i] = pair;
    }
    void grow() {
        const std::vector<Pair> old = std::exchange(pairs_, std::vector<Pair>(pairs_.empty() ? 1024 : 2 * pairs_.size()));
        // From a free place on, so that those of one thing keep their order over the table's end too.
        std::size_t start = 0;
        while (start < old.size() && old[start].user)
            ++start;
        for (std::size_t i = 0; i < old.size(); ++i)
            if (const Pair& pair = old[(start + i) & (old.size() - 1)]; pair.user)
                put(pair);
    }

    std::vector<Pair> pairs_;  // a power of two of them, at least half of them free
    std::size_t count_ = 0;
};

}  // namespace reck2::lean
