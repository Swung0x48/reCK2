#pragma once

// Structures as words, in the order they are put in: of keys that are compared whole (key_of, print_cpp.hpp;
// site_form, stencils.hpp).

#include <cstdint>
#include <string_view>
#include <vector>

#include "reck2/lean/print_cpp.hpp"

namespace reck2::lean {

class Words {
public:
    std::vector<std::uint32_t> words;

    void put(std::uint32_t v) { words.push_back(v); }
    void put(std::string_view s) {
        put(static_cast<std::uint32_t>(s.size()));
        for (const char c : s)
            put(static_cast<unsigned char>(c));
    }
    void put(program::Guid g) {
        put(g.d1);
        put(g.d2);
    }
    void put(const Place& p) {
        put(static_cast<std::uint32_t>(p.where));
        put(p.at);
        put(p.size);
    }
    void put(const SiteShape::Operand& o) {
        put(o.place);
        put(o.type);
        put(o.object_class);
        put(o.from_float ? 1u : 0u);
        put(o.copies);
    }
    template <typename T>
    void put(const std::vector<T>& list) {
        put(static_cast<std::uint32_t>(list.size()));
        for (const T& item : list)
            put(item);
    }
    void put(const SiteShape& s) {
        put(s.in);
        put(s.out);
        put(s.local);
        put(s.ports);
        put(s.target);
        put(s.target_class);
        put(s.manager);
        put(std::string_view(s.operation ? s.operation->function : ""));
        put(s.swapped ? 1u : 0u);
    }
};

}  // namespace reck2::lean
