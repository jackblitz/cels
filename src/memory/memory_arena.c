/** @file memory_arena.c
 * @brief Dual alternating 64 MiB thread-local virtual scratch arenas (s_tlsScratch[2]),
 *        16-deep stack slab arenas, CelRetain routing, and Debug 0xDD poisoning.
 */
#include "memory_internal.h"

static CEL_THREAD_LOCAL CelMem   s_tlsScratch[2];
static CEL_THREAD_LOCAL CelMem   s_tlsSlabStack[CEL_MEM_MAX_SLAB_STACK];
static CEL_THREAD_LOCAL uint32_t s_tlsSlabDepth   = 0u;
static CEL_THREAD_LOCAL CelMem  *s_tlsActiveArena = NULL;
static CEL_THREAD_LOCAL CelMem  *s_tlsParentArena = NULL;

CelMem *_CelMemActiveArena(void) {
    return s_tlsActiveArena;
}

CelMem *_CelMemRetainArena(void) {
    return s_tlsParentArena;
}

bool _CelMemDebugPoisonActive(void) {
#ifndef NDEBUG
    return true;
#else
    return false;
#endif
}

CelArenaGuard _CelMemBeginArena(void) {
    CelArenaGuard guard;
    memset(&guard, 0, sizeof(guard));

    /* Alternate between s_tlsScratch[0] and s_tlsScratch[1] so nested CelArena
     * never aliases the enclosing arena when CelRetain writes surviving outputs! */
    CelMem *const chosen = (s_tlsActiveArena == &s_tlsScratch[0])
                               ? &s_tlsScratch[1]
                               : &s_tlsScratch[0];

    if (chosen->magic != CEL_MEM_MAGIC ||
        chosen->mode == (uint32_t)CEL_MEM_UNINITIALIZED) {
        *chosen = _CelMemCreateWithMax(CEL_MEM_SCRATCH_RESERVE);
        if (chosen->magic != CEL_MEM_MAGIC) {
            return guard;
        }
    }

    guard.rewindMem       = chosen;
    guard.prevActive      = s_tlsActiveArena;
    guard.prevParent      = s_tlsParentArena;
    guard.savedOffset     = chosen->offset;
    guard.slabSlotPlusOne = 0u;
    guard.active          = true;

    chosen->scopeDepth += 1u;
    s_tlsParentArena    = s_tlsActiveArena;
    s_tlsActiveArena    = chosen;
    return guard;
}

CelArenaGuard _CelMemBeginRetain(void) {
    CelArenaGuard guard;
    memset(&guard, 0, sizeof(guard));

    if (s_tlsParentArena == NULL || s_tlsParentArena->magic != CEL_MEM_MAGIC ||
        s_tlsParentArena->mode == (uint32_t)CEL_MEM_UNINITIALIZED) {
        (void)CelError.report(
            CEL_ERR_STATE, "cels.memory", cel_source_here(),
            "CelRetain requires an enclosing parent CelArena or CelSlabArena scope");
        return guard;
    }

    /* Route allocations directly into s_tlsParentArena without rewinding on scope exit */
    guard.rewindMem       = NULL;
    guard.prevActive      = s_tlsActiveArena;
    guard.prevParent      = s_tlsParentArena;
    guard.savedOffset     = 0u;
    guard.slabSlotPlusOne = 0u;
    guard.active          = true;

    s_tlsActiveArena = s_tlsParentArena;
    return guard;
}

CelArenaGuard _CelMemBeginSlabArena(void *buf, size_t sizeBytes) {
    CelArenaGuard guard;
    memset(&guard, 0, sizeof(guard));

    if (buf == NULL || sizeBytes == 0u || (((uintptr_t)buf) % 64u) != 0u) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.memory", cel_source_here(),
            "CelSlabArena requires a non-NULL 64-byte-aligned buffer and sizeBytes > 0");
        return guard;
    }
    if (s_tlsSlabDepth >= CEL_MEM_MAX_SLAB_STACK) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.memory", cel_source_here(),
            "CelSlabArena nesting depth (%u) exceeded maximum %u",
            s_tlsSlabDepth, (unsigned)CEL_MEM_MAX_SLAB_STACK);
        return guard;
    }

    const uint32_t slotIdx = s_tlsSlabDepth++;
    CelMem *const slot = &s_tlsSlabStack[slotIdx];
    *slot = _CelMemFromSlab(buf, sizeBytes);
    slot->scopeDepth = 1u;

    guard.rewindMem       = slot;
    guard.prevActive      = s_tlsActiveArena;
    guard.prevParent      = s_tlsParentArena;
    guard.savedOffset     = 0u;
    guard.slabSlotPlusOne = slotIdx + 1u;
    guard.active          = true;

    s_tlsParentArena = s_tlsActiveArena;
    s_tlsActiveArena = slot;
    return guard;
}

void _CelMemEndArena(CelArenaGuard *guard) {
    if (guard == NULL || !guard->active) {
        return;
    }

    CelMem *const mem = guard->rewindMem;
    if (mem != NULL && mem->magic == CEL_MEM_MAGIC) {
#ifndef NDEBUG
        if (mem->offset > guard->savedOffset && mem->base != NULL) {
            memset(mem->base + guard->savedOffset,
                   (int)CEL_MEM_POISON_BYTE,
                   mem->offset - guard->savedOffset);
        }
#endif
        mem->offset = guard->savedOffset;
        if (mem->scopeDepth > 0u) {
            mem->scopeDepth -= 1u;
        }

        /* Auto-trim spiky multi-megabyte temporary allocations back to 1 MiB
         * when returning a scratch arena to its root watermark (offset == 0). */
        if ((mem == &s_tlsScratch[0] || mem == &s_tlsScratch[1]) &&
            guard->savedOffset == 0u && mem->scopeDepth == 0u &&
            mem->committed > CEL_MEM_WARM_TRIM_THRESHOLD) {
            _CelMemClear(mem);
        }
    }

    if (guard->slabSlotPlusOne > 0u) {
        const uint32_t slotIdx = guard->slabSlotPlusOne - 1u;
        if (slotIdx < CEL_MEM_MAX_SLAB_STACK) {
            memset(&s_tlsSlabStack[slotIdx], 0, sizeof(CelMem));
        }
        s_tlsSlabDepth = slotIdx;
    }

    s_tlsActiveArena = guard->prevActive;
    s_tlsParentArena = guard->prevParent;
    guard->active    = false;
}
