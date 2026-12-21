/* The definitions of Bochs's generated config.h that the files under bochs/
 * use, and nothing else. Written for reCK2 (BSD-3-Clause, ../../README.md); it
 * stands in for Bochs's config.h and is not taken from it. */
#ifndef RECK2_BOCHS_FPU_CONFIG_H
#define RECK2_BOCHS_FPU_CONFIG_H

#include <stdint.h>

typedef uint8_t Bit8u;
typedef int8_t Bit8s;
typedef uint16_t Bit16u;
typedef int16_t Bit16s;
typedef uint32_t Bit32u;
typedef int32_t Bit32s;
typedef uint64_t Bit64u;
typedef int64_t Bit64s;

#define BX_CONST64(x) (x##LL)
#define BX_CPP_INLINE inline

/* Every target platform of reCK2 is little endian. */
#define BX_LITTLE_ENDIAN

/* Only speed depends on these two: the code computes the same integers
 * either way (checked across the builds, docs/spec/x87-ops.md section 6). */
#if defined(__SIZEOF_INT128__)
#define BX_HAVE_INT128 1
#else
#define BX_HAVE_INT128 0
#endif
#if defined(__GNUC__)
#define BX_HAVE___BUILTIN_CLZ 1
#else
#define BX_HAVE___BUILTIN_CLZ 0
#endif

#endif
