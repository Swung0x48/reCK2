// What a build of printed code does around a script (reck2_add_native_code, src/blocks/CMakeLists.txt), for the one of
// lean_test.
#include "CKAll.h"

#include "reck2/blocks/site_view.hpp"

namespace {
#include "data/printed_site.cpp"
}

const reck2::lean::native::Module& printed_site() {
    return script_site::module;
}
