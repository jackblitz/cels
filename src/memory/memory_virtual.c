/** @file memory_virtual.c
 * @brief Virtual OS page-reserving CelMem implementation (POSIX mmap/mprotect,
 *        Win32 VirtualAlloc, and pure-C99 CELS_FREESTANDING fallback).
 */
#if !defined(CELS_FREESTANDING) && !defined(_WIN32)
    #ifndef _DEFAULT_SOURCE
        #define _DEFAULT_SOURCE
    #endif
    #ifndef _POSIX_C_SOURCE
        #define _POSIX_C_SOURCE 200809L
    #endif
    #ifdef __APPLE__
        #ifndef _DARWIN_C_SOURCE
            #define _DARWIN_C_SOURCE
        #endif
    #endif
#endif

#include "memory_internal.h"

#if defined(CELS_FREESTANDING)
    #include <stdlib.h>
#elif defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
#else
    #include <sys/mman.h>
    #ifndef MAP_ANONYMOUS
        #ifdef MAP_ANON
            #define MAP_ANONYMOUS MAP_ANON
        #endif
    #endif
#endif

static void _CelMemAutoDropHook(void *ptr) {
    _CelMemDrop((CelMem *)ptr);
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((constructor))
static void _CelMemRegisterAutoHookCtor(void) {
    cel_detail_register_auto_hook(CEL_MEM_MAGIC, _CelMemAutoDropHook);
}
#endif

static void _CelMemEnsureAutoHook(void) {
    static uint32_t s_registered = 0u;
    if (__atomic_load_n(&s_registered, __ATOMIC_ACQUIRE) == 0u) {
        cel_detail_register_auto_hook(CEL_MEM_MAGIC, _CelMemAutoDropHook);
        __atomic_store_n(&s_registered, 1u, __ATOMIC_RELEASE);
    }
}

CelMem _CelMemCreateWithMax(size_t maxReserveBytes) {
    CelMem mem;
    memset(&mem, 0, sizeof(mem));

    if (maxReserveBytes == 0u) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.memory", cel_source_here(),
            "CelMemory.createWithMax requires maxReserveBytes > 0");
        return mem;
    }

    size_t reserveCap = 0u;
    if (!_CelMemAlignUpChecked(maxReserveBytes, CEL_MEM_COMMIT_STEP, &reserveCap)) {
        (void)CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.memory", cel_source_here(),
            "Requested virtual reserve %zu overflows size_t", maxReserveBytes);
        return mem;
    }

    _CelMemEnsureAutoHook();

#if defined(CELS_FREESTANDING)
    if (reserveCap > CELS_FREESTANDING_MAX_CAP && maxReserveBytes >= CEL_MEM_SCRATCH_RESERVE) {
        reserveCap = CELS_FREESTANDING_MAX_CAP;
    }
    if (reserveCap > (SIZE_MAX - 64u)) {
        (void)CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.memory", cel_source_here(),
            "Freestanding fallback allocation size overflow");
        return mem;
    }
    void *const raw = calloc(1u, reserveCap + 64u);
    if (raw == NULL) {
        (void)CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.memory", cel_source_here(),
            "Freestanding calloc(%zu) failed", reserveCap);
        return mem;
    }
    const uintptr_t alignedAddr = ((uintptr_t)raw + 63u) & ~(uintptr_t)63u;
    mem.magic          = CEL_MEM_MAGIC;
    mem.mode           = (uint32_t)CEL_MEM_FALLBACK;
    mem.base           = (uint8_t *)alignedAddr;
    mem.offset         = 0u;
    mem.committed      = reserveCap;
    mem.capacity       = reserveCap;
    mem.commitPageSize = 0u;
    mem.backingHandle  = (uintptr_t)raw;
    return mem;
#elif defined(_WIN32)
    void *const base = VirtualAlloc(NULL, reserveCap, MEM_RESERVE, PAGE_NOACCESS);
    if (base == NULL) {
        (void)CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.memory", cel_source_here(),
            "VirtualAlloc(MEM_RESERVE, %zu) failed", reserveCap);
        return mem;
    }
    mem.magic          = CEL_MEM_MAGIC;
    mem.mode           = (uint32_t)CEL_MEM_VIRTUAL;
    mem.base           = (uint8_t *)base;
    mem.offset         = 0u;
    mem.committed      = 0u;
    mem.capacity       = reserveCap;
    mem.commitPageSize = CEL_MEM_COMMIT_STEP;
    return mem;
#else
    void *const base = mmap(NULL, reserveCap, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) {
        (void)CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.memory", cel_source_here(),
            "mmap(PROT_NONE, %zu) failed", reserveCap);
        return mem;
    }
    mem.magic          = CEL_MEM_MAGIC;
    mem.mode           = (uint32_t)CEL_MEM_VIRTUAL;
    mem.base           = (uint8_t *)base;
    mem.offset         = 0u;
    mem.committed      = 0u;
    mem.capacity       = reserveCap;
    mem.commitPageSize = CEL_MEM_COMMIT_STEP;
    return mem;
#endif
}

CelMem _CelMemCreate(void) {
    return _CelMemCreateWithMax(CEL_MEM_DEFAULT_RESERVE);
}

CelMem _CelMemFromSlab(void *buf, size_t sizeBytes) {
    CelMem mem;
    memset(&mem, 0, sizeof(mem));

    if (buf == NULL || sizeBytes == 0u) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.memory", cel_source_here(),
            "CelMemory.fromSlab requires non-NULL buffer and sizeBytes > 0");
        return mem;
    }

    _CelMemEnsureAutoHook();

    mem.magic          = CEL_MEM_MAGIC;
    mem.mode           = (uint32_t)CEL_MEM_SLAB;
    mem.base           = (uint8_t *)buf;
    mem.offset         = 0u;
    mem.committed      = sizeBytes;
    mem.capacity       = sizeBytes;
    mem.commitPageSize = 0u;
    return mem;
}

void _CelMemClear(CelMem *mem) {
    if (mem == NULL || mem->magic != CEL_MEM_MAGIC ||
        mem->mode == (uint32_t)CEL_MEM_UNINITIALIZED) {
        return;
    }

    const size_t previousOffset = mem->offset;
    mem->offset = 0u;

#if !defined(CELS_FREESTANDING)
    if (mem->mode == (uint32_t)CEL_MEM_VIRTUAL &&
        mem->committed > CEL_MEM_WARM_TRIM_THRESHOLD) {
        uint8_t *const trimStart = mem->base + CEL_MEM_WARM_TRIM_THRESHOLD;
        const size_t   trimBytes = mem->committed - CEL_MEM_WARM_TRIM_THRESHOLD;
    #if defined(_WIN32)
        if (VirtualFree(trimStart, trimBytes, MEM_DECOMMIT)) {
            mem->committed = CEL_MEM_WARM_TRIM_THRESHOLD;
        }
    #else
        void *const remapped = mmap(
            trimStart, trimBytes, PROT_NONE,
            MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (remapped != MAP_FAILED) {
            mem->committed = CEL_MEM_WARM_TRIM_THRESHOLD;
        }
    #endif
    }
#endif

#ifndef NDEBUG
    {
        const size_t poisonBytes = (previousOffset < mem->committed) ? previousOffset : mem->committed;
        if (poisonBytes > 0u && mem->base != NULL) {
            memset(mem->base, (int)CEL_MEM_POISON_BYTE, poisonBytes);
        }
    }
#else
    (void)previousOffset;
#endif
}

void _CelMemDrop(CelMem *mem) {
    if (mem == NULL || mem->magic != CEL_MEM_MAGIC ||
        mem->mode == (uint32_t)CEL_MEM_UNINITIALIZED) {
        if (mem != NULL) {
            memset(mem, 0, sizeof(*mem));
        }
        return;
    }

#if defined(CELS_FREESTANDING)
    if (mem->mode == (uint32_t)CEL_MEM_FALLBACK && mem->backingHandle != 0u) {
        free((void *)mem->backingHandle);
    }
#elif defined(_WIN32)
    if (mem->mode == (uint32_t)CEL_MEM_VIRTUAL && mem->base != NULL) {
        (void)VirtualFree(mem->base, 0u, MEM_RELEASE);
    }
#else
    if (mem->mode == (uint32_t)CEL_MEM_VIRTUAL && mem->base != NULL) {
        (void)munmap(mem->base, mem->capacity);
    }
#endif

    memset(mem, 0, sizeof(*mem));
}

static bool _CelMemCommitPages(CelMem *mem, size_t requiredOffset) {
    if (requiredOffset <= mem->committed) {
        return true;
    }
    if (mem->mode != (uint32_t)CEL_MEM_VIRTUAL || mem->commitPageSize == 0u) {
        return false;
    }

    size_t newCommitted = 0u;
    if (!_CelMemAlignUpChecked(requiredOffset, mem->commitPageSize, &newCommitted)) {
        return false;
    }
    if (newCommitted > mem->capacity) {
        newCommitted = mem->capacity;
    }
    if (newCommitted < requiredOffset) {
        return false;
    }

    const size_t deltaBytes = newCommitted - mem->committed;
#if defined(CELS_FREESTANDING)
    (void)deltaBytes;
    return false;
#elif defined(_WIN32)
    if (VirtualAlloc(mem->base + mem->committed, deltaBytes, MEM_COMMIT, PAGE_READWRITE) == NULL) {
        return false;
    }
    mem->committed = newCommitted;
    return true;
#else
    if (mprotect(mem->base + mem->committed, deltaBytes, PROT_READ | PROT_WRITE) != 0) {
        return false;
    }
    mem->committed = newCommitted;
    return true;
#endif
}

void *_CelMemAllocSlow(CelMem *memOrNull, size_t sizeBytes, size_t alignBytes) {
    if (sizeBytes == 0u) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.memory", cel_source_here(),
            "Zero-byte allocation requested");
        return NULL;
    }
    if (sizeBytes == SIZE_MAX) {
        (void)CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.memory", cel_source_here(),
            "Array allocation size multiplication overflowed size_t");
        return NULL;
    }
    if (!_CelMemIsPowerOfTwo(alignBytes)) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.memory", cel_source_here(),
            "Allocation alignment %zu must be a non-zero power of two", alignBytes);
        return NULL;
    }

    const size_t effectiveAlign = (alignBytes < 16u) ? 16u : alignBytes;
    CelMem *const target = (memOrNull != NULL) ? memOrNull : _CelMemActiveArena();
    if (target == NULL || target->magic != CEL_MEM_MAGIC ||
        target->mode == (uint32_t)CEL_MEM_UNINITIALIZED) {
        (void)CelError.report(
            CEL_ERR_STATE, "cels.memory", cel_source_here(),
            "No active CelArena scope for ambient allocation; open CelArena { ... } or pass initialized CelMem");
        return NULL;
    }

    size_t alignedOffset = 0u;
    if (!_CelMemAlignUpChecked(target->offset, effectiveAlign, &alignedOffset)) {
        (void)CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.memory", cel_source_here(),
            "Arena offset alignment overflowed size_t");
        return NULL;
    }
    if (alignedOffset > target->capacity || sizeBytes > (target->capacity - alignedOffset)) {
        (void)CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.memory", cel_source_here(),
            "Arena capacity exhausted (needed %zu bytes at offset %zu, capacity %zu)",
            sizeBytes, alignedOffset, target->capacity);
        return NULL;
    }

    const size_t endOffset = alignedOffset + sizeBytes;
    if (endOffset > target->committed && !_CelMemCommitPages(target, endOffset)) {
        (void)CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.memory", cel_source_here(),
            "Failed to commit OS virtual memory pages up to %zu bytes", endOffset);
        return NULL;
    }

    target->offset = endOffset;
    return target->base + alignedOffset;
}

CelMemoryStats _CelMemStats(const CelMem *memOrNull) {
    const CelMem *const target = (memOrNull != NULL) ? memOrNull : _CelMemActiveArena();
    CelMemoryStats stats;
    memset(&stats, 0, sizeof(stats));
    if (target != NULL && target->magic == CEL_MEM_MAGIC &&
        target->mode != (uint32_t)CEL_MEM_UNINITIALIZED) {
        stats.usedBytes      = target->offset;
        stats.committedBytes = target->committed;
        stats.capacityBytes  = target->capacity;
        stats.scopeDepth     = target->scopeDepth;
    }
    return stats;
}
