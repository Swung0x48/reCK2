#include "dump.hpp"

namespace ck_load {

std::vector<CKBehaviorLink*> links_of(CKBehaviorIO& port) {
    struct Open : CKBehaviorIO {
        static XSObjectPointerArray CKBehaviorIO::* links() { return &Open::m_Links; }
    };
    std::vector<CKBehaviorLink*> links;
    for (CKObject* link : port.*Open::links()) links.push_back(static_cast<CKBehaviorLink*>(link));
    return links;
}

void run_functions(CKContext&) {}

}  // namespace ck_load
