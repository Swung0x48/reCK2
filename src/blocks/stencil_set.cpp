#include "reck2/blocks/stencil_set.hpp"

#if defined(RECK2_STENCILS)
#include RECK2_STENCILS
#elif defined(RECK2_NO_STENCILS)
const reck2::blocks::StencilSet* reck2::blocks::stencil_set() { return nullptr; }
const reck2::blocks::StencilSet* reck2::blocks::indexed::stencil_set() { return nullptr; }
#else
#error "Nobody said whether this system has a table: reck2_built_in_stencils (stencils/built_in.cmake)."
#endif
