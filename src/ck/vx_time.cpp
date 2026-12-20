// VxTimeProfiler::Reset, needed because CKContext holds eight profilers whose
// inline constructor calls it. VxMath's own versions (VxTimeProfilerSDL3.cpp,
// VxTimeProfilerPosix.cpp) read the wall clock; reCK2 reads no clock
// (docs/impl/conventions.md: results depend on the inputs only; the time a
// block sees will come from the VM, n1-handles.md H9). So the start time is 0.

#include <cstring>

#include "VxTimeProfiler.h"

void VxTimeProfiler::Reset() {
    std::memset(Times, 0, sizeof(Times));
}
