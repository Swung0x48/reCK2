#include "dump.hpp"

namespace ck_load {

std::shared_ptr<void> run_functions(CKContext&) { return nullptr; }

bool check_snapshots(CKContext&, std::ostream& out) {
    out << "  no snapshots with these classes\n";
    return false;
}

}  // namespace ck_load
