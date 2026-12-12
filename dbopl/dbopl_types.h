/*
 * The few DOSBox definitions that dbopl.cpp needs, in place of DOSBox's
 * dosbox.h and adlib.h (msdos-player).
 */
#ifndef DBOPL_TYPES_H
#define DBOPL_TYPES_H

#include <stdint.h>
#include <stddef.h>

typedef uint8_t   Bit8u;
typedef int8_t    Bit8s;
typedef uint16_t  Bit16u;
typedef int16_t   Bit16s;
typedef uint32_t  Bit32u;
typedef int32_t   Bit32s;
typedef uintptr_t Bitu;
typedef intptr_t  Bits;

#if defined(__GNUC__)
#define INLINE inline __attribute__((always_inline))
#define GCC_UNLIKELY(x) __builtin_expect(!!(x), 0)
#elif defined(_MSC_VER)
#define INLINE __forceinline
#define GCC_UNLIKELY(x) (x)
#else
#define INLINE inline
#define GCC_UNLIKELY(x) (x)
#endif
#define DB_FASTCALL

#endif
