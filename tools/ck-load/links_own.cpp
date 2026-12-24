#include "../../src/classes/access.hpp"
#include "dump.hpp"

namespace ck_load {

std::vector<CKBehaviorLink*> links_of(CKBehaviorIO& port) {
    using reck2::own::Access;
    const reck2::own::Engine& engine = Access::engine(port.GetCKContext());
    std::vector<CKBehaviorLink*> links;
    for (const reck2::program::Ref link : engine.scripts.module.io(Access::id(&port))->links)
        links.push_back(static_cast<CKBehaviorLink*>(engine.object(link)));
    return links;
}

}  // namespace ck_load
