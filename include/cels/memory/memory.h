/** @file memory.h
 * @brief 64B cacheline-aligned CelMem, zero-call inline CelMemory bump fast paths,
 *        and lexical RAII bump arenas (CelArena, CelRetain, CelSlabArena).
 */
#ifndef CELS_MEMORY_MEMORY_H
#define CELS_MEMORY_MEMORY_H

#include <string.h>
#include "cels/base/platform.h"
#include "cels/base/error.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum CelMemMode {
    CEL_MEM_UNINITIALIZED = 0,
    CEL_MEM_SLAB          = 1,
    CEL_MEM_VIRTUAL       = 2,
    CEL_MEM_FALLBACK      = 3
} CelMemMode;

typedef struct CEL_ALIGN64 CelMem {
    uint32_t  magic;          /**< Offset 0: CEL_MEM_MAGIC when initialized, 0 when dropped. */
    uint32_t  mode;           /**< Offset 4: CelMemMode discriminant.                        */
    uint8_t  *base;           /**< 64B-aligned base pointer.                                 */
    size_t    offset;         /**< Current linear bump offset in bytes.                      */
    size_t    committed;      /**< Committed physical bytes (== capacity for SLAB/FALLBACK). */
    size_t    capacity;       /**< Total reserved or slab byte capacity.                     */
    size_t    commitPageSize; /**< OS commit granularity (64 KiB for VIRTUAL, 0 otherwise).  */
    uint32_t  scopeDepth;     /**< Active lexical CelArena guard nesting count.              */
    uint32_t  flags;          /**< Reserved flags (0).                                       */
    uintptr_t backingHandle;  /**< Raw allocation handle in CELS_FREESTANDING fallback mode. */
} CelMem;

CEL_STATIC_ASSERT(sizeof(CelMem) == 64u, cel_mem_size_64);
CEL_STATIC_ASSERT(offsetof(CelMem, magic) == 0u, cel_mem_magic_offset_0);
CEL_STATIC_ASSERT(offsetof(CelMem, mode) == 4u, cel_mem_mode_offset_4);

typedef struct CelMemoryStats {
    size_t   usedBytes;
    size_t   committedBytes;
    size_t   capacityBytes;
    uint32_t scopeDepth;
    uint32_t _pad0;
} CelMemoryStats;

typedef struct CelArenaGuard {
    CelMem  *rewindMem;
    CelMem  *prevActive;
    CelMem  *prevParent;
    size_t   savedOffset;
    uint32_t slabSlotPlusOne;
    bool     active;
    uint8_t  _pad0[3];
} CelArenaGuard;

CelMem         _CelMemCreate(void);
CelMem         _CelMemCreateWithMax(size_t maxReserveBytes);
CelMem         _CelMemFromSlab(void *buf, size_t sizeBytes);
void           _CelMemClear(CelMem *mem);
void           _CelMemDrop(CelMem *mem);
void          *_CelMemAllocSlow(CelMem *memOrNull, size_t sizeBytes, size_t alignBytes);
CelMemoryStats _CelMemStats(const CelMem *memOrNull);
CelMem        *_CelMemActiveArena(void);
CelMem        *_CelMemRetainArena(void);
CelArenaGuard  _CelMemBeginArena(void);
CelArenaGuard  _CelMemBeginRetain(void);
CelArenaGuard  _CelMemBeginSlabArena(void *buf, size_t sizeBytes);
void           _CelMemEndArena(CelArenaGuard *guard);
bool           _CelMemDebugPoisonActive(void);

/* Zero-call inline fast path when allocating within committed capacity of an explicit CelMem */
CEL_INLINE void *_CelMemAllocAlignedInline(CelMem *memOrNull, size_t sizeBytes, size_t alignBytes) {
    if (memOrNull != NULL && memOrNull->magic == CEL_MEM_MAGIC &&
        memOrNull->mode != (uint32_t)CEL_MEM_UNINITIALIZED &&
        sizeBytes > 0u && alignBytes >= 16u && (alignBytes & (alignBytes - 1u)) == 0u) {
        const size_t mask = alignBytes - 1u;
        if (memOrNull->offset <= (SIZE_MAX - mask)) {
            const size_t alignedOffset = (memOrNull->offset + mask) & ~mask;
            if (alignedOffset <= memOrNull->committed &&
                sizeBytes <= (memOrNull->committed - alignedOffset)) {
                uint8_t *const ptr = memOrNull->base + alignedOffset;
                memOrNull->offset = alignedOffset + sizeBytes;
                return ptr;
            }
        }
    }
    return _CelMemAllocSlow(memOrNull, sizeBytes, alignBytes);
}

CEL_INLINE void *_CelMemAllocInline(CelMem *memOrNull, size_t sizeBytes) {
    return _CelMemAllocAlignedInline(memOrNull, sizeBytes, 16u);
}

CEL_INLINE void *_CelMemAllocZeroedInline(CelMem *memOrNull, size_t sizeBytes) {
    void *const ptr = _CelMemAllocAlignedInline(memOrNull, sizeBytes, 16u);
    if (ptr != NULL) {
        memset(ptr, 0, sizeBytes);
    }
    return ptr;
}

CEL_INLINE void *_CelMemAllocArrayZeroedInline(CelMem *memOrNull, size_t elemSize, size_t count) {
    if (elemSize == 0u || count == 0u) {
        return _CelMemAllocSlow(memOrNull, 0u, 16u);
    }
    if (count > (SIZE_MAX / elemSize)) {
        return _CelMemAllocSlow(memOrNull, SIZE_MAX, 16u);
    }
    return _CelMemAllocZeroedInline(memOrNull, elemSize * count);
}

typedef struct CelMemoryApi {
    CelMem         (*create)(void);
    CelMem         (*createWithMax)(size_t maxReserveBytes);
    CelMem         (*fromSlab)(void *buf, size_t sizeBytes);
    void           (*clear)(CelMem *mem);
    void           (*drop)(CelMem *mem);
    void          *(*alloc)(CelMem *memOrNull, size_t sizeBytes);
    void          *(*allocZeroed)(CelMem *memOrNull, size_t sizeBytes);
    void          *(*allocArrayZeroed)(CelMem *memOrNull, size_t elemSize, size_t count);
    void          *(*allocAligned)(CelMem *memOrNull, size_t sizeBytes, size_t alignBytes);
    CelMemoryStats (*stats)(const CelMem *memOrNull);
    CelMem        *(*activeArena)(void);
    CelMem        *(*retainArena)(void);
    CelArenaGuard  (*beginArena)(void);
    CelArenaGuard  (*beginRetain)(void);
    CelArenaGuard  (*beginSlabArena)(void *buf, size_t sizeBytes);
    void           (*endArena)(CelArenaGuard *guard);
} CelMemoryApi;

#define CEL_MEMORY_API_INIT { \
    _CelMemCreate, \
    _CelMemCreateWithMax, \
    _CelMemFromSlab, \
    _CelMemClear, \
    _CelMemDrop, \
    _CelMemAllocInline, \
    _CelMemAllocZeroedInline, \
    _CelMemAllocArrayZeroedInline, \
    _CelMemAllocAlignedInline, \
    _CelMemStats, \
    _CelMemActiveArena, \
    _CelMemRetainArena, \
    _CelMemBeginArena, \
    _CelMemBeginRetain, \
    _CelMemBeginSlabArena, \
    _CelMemEndArena \
}

static CEL_MAYBE_UNUSED const CelMemoryApi CelMemory = CEL_MEMORY_API_INIT;

CEL_INLINE void _CelArenaAutoEnd(CelArenaGuard *guard) {
    if (guard != NULL && guard->active) {
        CelMemory.endArena(guard);
    }
}

/* Zone 1 Scoped C99 Bump Arenas (safe with early return, break, and normal '}' exit) */
#define CEL_DETAIL_ARENA_LOOP(guardVar, initExpr) \
    for (CEL_CLEANUP(_CelArenaAutoEnd) CelArenaGuard guardVar = (initExpr); \
         guardVar.active; \
         _CelArenaAutoEnd(&guardVar))

#define CelArena  CEL_DETAIL_ARENA_LOOP(CEL_PP_CAT(_cel_ag_, __LINE__), CelMemory.beginArena())
#define CelRetain CEL_DETAIL_ARENA_LOOP(CEL_PP_CAT(_cel_rg_, __LINE__), CelMemory.beginRetain())

#define CEL_DETAIL_SLAB_ARENA_IMPL(sizeBytes, id) \
    for (int CEL_PP_CAT(_cel_sa_once_, id) = 1; CEL_PP_CAT(_cel_sa_once_, id); ) \
        for (CEL_ALIGN64 uint8_t CEL_PP_CAT(_cel_sa_buf_, id)[(sizeBytes)]; \
             CEL_PP_CAT(_cel_sa_once_, id); \
             CEL_PP_CAT(_cel_sa_once_, id) = 0) \
            CEL_DETAIL_ARENA_LOOP( \
                CEL_PP_CAT(_cel_sg_, id), \
                CelMemory.beginSlabArena( \
                    CEL_PP_CAT(_cel_sa_buf_, id), \
                    sizeof(CEL_PP_CAT(_cel_sa_buf_, id))))

#define CelSlabArena(sizeBytes) CEL_DETAIL_SLAB_ARENA_IMPL((sizeBytes), __LINE__)

#define CelAlloc(Type)                       ((Type *)CelMemory.allocZeroed(NULL, sizeof(Type)))
#define CelAllocArray(Type, count)           ((Type *)CelMemory.allocArrayZeroed(NULL, sizeof(Type), (size_t)(count)))
#define CelAllocIn(memPtr, Type)             ((Type *)CelMemory.allocZeroed((memPtr), sizeof(Type)))
#define CelAllocArrayIn(memPtr, Type, count) ((Type *)CelMemory.allocArrayZeroed((memPtr), sizeof(Type), (size_t)(count)))

#ifdef __cplusplus
}
#endif

#endif /* CELS_MEMORY_MEMORY_H */
