#pragma once

// The compiled code a host keeps, by content (docs/spec/lean-code.md section
// 7). A Cache belongs to the host object that made it, a VM or a CKContext's
// driver; one thread at a time uses it. The key is the whole Source, that is,
// everything the compiler reads: the hash only finds the candidates, then the
// sources are compared. A script copied from another gets no shortcut. In
// memory only.

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <utility>

#include "reck2/lean/code.hpp"
#include "reck2/lean/source.hpp"

namespace reck2::lean {

// A Source with its outline and, once somebody asked for it, its code; shared by its instances.
class Compiled {
public:
    explicit Compiled(Source from) : source(std::move(from)), outline(outline_of(source)) {}

    // Compiled at the first call. Nobody asks for a script that runs by native code from start to end.
    const Code& code() const {
        if (!code_)
            code_ = std::make_unique<const Code>(compile(source));
        return *code_;
    }

    const Source source;
    const Outline outline;

private:
    mutable std::unique_ptr<const Code> code_;
};

class Cache {
public:
    // Of `source`: the kept one when there is an equal source, else made now
    // and kept.
    std::shared_ptr<const Compiled> get(Source source);

    std::uint64_t compiles() const { return compiles_; }  // made by get(), whether anybody asked for the code or not
    std::uint64_t hits() const { return hits_; }

private:
    std::unordered_multimap<std::uint64_t, std::shared_ptr<const Compiled>> kept_;  // by hash
    std::uint64_t compiles_ = 0;
    std::uint64_t hits_ = 0;
};

}  // namespace reck2::lean
