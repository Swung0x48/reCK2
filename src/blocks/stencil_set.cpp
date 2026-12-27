#include "stencil_set.hpp"

#if defined(_WIN32) && defined(_M_X64)
#include "stencils/windows-x64.inc"
#elif defined(_WIN32) && defined(_M_IX86)
#include "stencils/windows-x86.inc"
#elif defined(__ANDROID__) && defined(__aarch64__)
#include "stencils/android-arm64.inc"
#elif defined(__linux__) && defined(__x86_64__)
#include "stencils/linux-x64.inc"
#elif defined(__linux__) && defined(__aarch64__)
#include "stencils/linux-arm64.inc"
#elif defined(__APPLE__) && defined(__aarch64__)
#include "stencils/macos-arm64.inc"
#else
namespace reck2::blocks {
const StencilSet* stencil_set() { return nullptr; }
}  // namespace reck2::blocks
#endif
