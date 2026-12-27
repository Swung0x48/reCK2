#include "reck2/blocks/stencil_set.hpp"

#if defined(RECK2_STENCILS)
#include RECK2_STENCILS  // stencils/built_in.cmake
#else
const reck2::blocks::StencilSet* reck2::blocks::stencil_set() { return nullptr; }
#endif
