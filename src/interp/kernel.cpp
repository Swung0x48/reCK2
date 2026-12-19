#include "reck2/interp/kernel.hpp"

#include <utility>

namespace reck2::interp {

void KernelRegistry::add(program::Guid guid, std::uint32_t version, KernelFn fn) {
    by_prototype_[{guid.d1, guid.d2, version}] = std::move(fn);
}

void KernelRegistry::add_host(std::uint32_t host, KernelFn fn) {
    if (host != 0)
        by_host_[host] = std::move(fn);
}

const KernelFn* KernelRegistry::find(const program::Module& m, program::Kernel k) const {
    if (k.host != 0) {
        const auto it = by_host_.find(k.host);
        return it == by_host_.end() || !it->second ? nullptr : &it->second;
    }
    const program::Prototype* p = m.prototype(k.prototype);
    if (!p)
        return nullptr;
    const auto it = by_prototype_.find({p->guid.d1, p->guid.d2, p->version});
    return it == by_prototype_.end() || !it->second ? nullptr : &it->second;
}

}  // namespace reck2::interp
