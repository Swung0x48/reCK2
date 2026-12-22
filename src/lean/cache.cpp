#include "reck2/lean/cache.hpp"

#include <utility>

namespace reck2::lean {

namespace {

// FNV-1a over 32-bit words. It need not cover every field, equality does; the
// lists' sizes are left out.
class Hash {
public:
    void add(std::uint32_t v) { h_ = (h_ ^ v) * 0x100000001b3ull; }
    void add(const std::vector<std::uint32_t>& list) {
        for (const std::uint32_t v : list)
            add(v);
    }
    std::uint64_t value() const { return h_; }

private:
    std::uint64_t h_ = 0xcbf29ce484222325ull;
};

std::uint64_t hash(const Source& s) {
    Hash h;
    for (const Source::Behavior& b : s.behaviors) {
        h.add(static_cast<std::uint32_t>(b.priority));
        h.add(b.function.prototype.d1);
        h.add(b.function.prototype.d2);
        h.add(b.function.host);
        h.add(b.links);
        h.add(b.subs);
    }
    for (const Source::Io& io : s.ios)
        h.add(io.links);
    for (const Source::Link& l : s.links) {
        h.add(l.start);
        h.add(l.end);
        h.add(static_cast<std::uint32_t>(l.delay));
    }
    return h.value();
}

}  // namespace

std::shared_ptr<const Compiled> Cache::get(Source source) {
    const std::uint64_t h = hash(source);
    const auto [first, last] = kept_.equal_range(h);
    for (auto it = first; it != last; ++it) {
        if (it->second->source == source) {
            ++hits_;
            return it->second;
        }
    }
    ++compiles_;
    Compiled made{std::move(source), {}};
    made.code = compile(made.source);
    return kept_.emplace(h, std::make_shared<const Compiled>(std::move(made)))->second;
}

void Cache::put(Compiled compiled) {
    const std::uint64_t h = hash(compiled.source);
    kept_.emplace(h, std::make_shared<const Compiled>(std::move(compiled)));
}

}  // namespace reck2::lean
