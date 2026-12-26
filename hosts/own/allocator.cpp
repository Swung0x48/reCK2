#include "allocator.h"

#if defined(RECK2_MIMALLOC)
#include <mimalloc-new-delete.h>  // defines them
const char* allocator_name() { return "mimalloc"; }
#else
const char* allocator_name() { return "system"; }
#endif
