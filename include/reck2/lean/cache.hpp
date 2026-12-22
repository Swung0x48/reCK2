#pragma once

// The compiled code a host keeps, by content (docs/spec/lean-code.md section
// 7). A Cache belongs to the host object that made it; several VMs may share
// one. The key is the whole Source, that is, everything the compiler reads:
// the hash only finds the candidates, then the sources are compared. A script
// copied from another gets no shortcut. In memory only.

#include <cstdint>
#include <memory>
#include <unordered_map>

#include "reck2/lean/code.hpp"
#include "reck2/lean/source.hpp"

namespace reck2::lean {

// A Source with its code, read only and shared by its instances.
struct Compiled {
    Source source;
    Code code;
};

class Cache {
public:
    // The code of `source`: a kept one when there is an equal source, else
    // compiled now and kept.
    std::shared_ptr<const Compiled> get(Source source);
    // Keeps `code` as that of its source, which must not be there yet.
    void put(Compiled compiled);

    std::uint64_t compiles() const { return compiles_; }  // by get()
    std::uint64_t hits() const { return hits_; }

private:
    std::unordered_multimap<std::uint64_t, std::shared_ptr<const Compiled>> kept_;  // by hash
    std::uint64_t compiles_ = 0;
    std::uint64_t hits_ = 0;
};

}  // namespace reck2::lean
