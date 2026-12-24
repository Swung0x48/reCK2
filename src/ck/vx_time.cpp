// VxTimeProfiler: CKContext holds eight whose inline constructor calls Reset, and
// the classes time scripts for a host that profiles. VxMath's own versions (VxTimeProfilerSDL3.cpp,
// VxTimeProfilerPosix.cpp) read the wall clock; reCK2 reads no clock
// (docs/impl/conventions.md: results depend on the inputs only; the time a
// block sees will come from the VM, n1-handles.md H9). So the start time is 0,
// and everything takes a millisecond: a test sees by it who asked for a time.

#include <cstring>

#include "VxTimeProfiler.h"

void VxTimeProfiler::Reset() {
    std::memset(Times, 0, sizeof(Times));
}

float VxTimeProfiler::Current() {
    return 1.0f;
}
