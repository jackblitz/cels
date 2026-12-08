/** @file memory_internal.h
 * @brief Internal constants and helpers shared across memory_virtual.c and memory_arena.c.
 */
#ifndef CELS_MEMORY_INTERNAL_H
#define CELS_MEMORY_INTERNAL_H

#include "cels/memory/memory.h"

#define CEL_MEM_DEFAULT_RESERVE      CEL_MB(256)
#define CEL_MEM_SCRATCH_RESERVE      CEL_MB(64)
#define CEL_MEM_COMMIT_STEP          CEL_KB(64)
#define CEL_MEM_WARM_TRIM_THRESHOLD  CEL_MB(1)
#define CEL_MEM_MAX_SLAB_STACK       16u
#define CEL_MEM_POISON_BYTE          0xDDu

#ifndef CELS_FREESTANDING_MAX_CAP
    #define CELS_FREESTANDING_MAX_CAP CEL_MB(4)
#endif

CEL_INLINE bool _CelMemIsPowerOfTwo(size_t x) {
    return x != 0u && (x & (x - 1u)) == 0u;
}

CEL_INLINE bool _CelMemAlignUpChecked(size_t value, size_t align, size_t *outAligned) {
    const size_t mask = align - 1u;
    if (value > (SIZE_MAX - mask)) {
        return false;
    }
    *outAligned = (value + mask) & ~mask;
    return true;
}

#endif /* CELS_MEMORY_INTERNAL_H */
