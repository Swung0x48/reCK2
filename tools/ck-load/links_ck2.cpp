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

std::shared_ptr<void> run_functions(CKContext&) { return nullptr; }

bool check_snapshots(CKContext&, std::ostream& out) {
    out << "  no snapshots with these classes\n";
    return false;
}

}  // namespace ck_load
