/** @file slot_pool.h
 * @brief Contiguous O(1) generation-checked CelSlotPool with zero-indirect-call
 *        CEL_INLINE handle lookup and Zone-1 typed pool helpers.
 */
#ifndef CELS_CONTAINER_SLOT_POOL_H
#define CELS_CONTAINER_SLOT_POOL_H

#include "cels/base/platform.h"
#include "cels/base/error.h"
#include "cels/container/handle.h"
#include "cels/memory/memory.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CEL_SLOT_POOL_FREE_END UINT32_MAX

typedef struct CelSlotAllocResult {
    CelRawHandle handle;
    void        *ptr;
} CelSlotAllocResult;

typedef struct CelSlotPool {
    uint8_t  *payloads;
    uint32_t *generations;
    uint32_t *freeNext;
    uint8_t  *alive;
    uint32_t  elemSize;
    uint32_t  elemStride;
    uint32_t  capacity;
    uint32_t  liveCount;
    uint32_t  highWaterMark;
    uint32_t  freeHead;
} CelSlotPool;

CelResult          _CelSlotPoolInit(CelSlotPool *pool, CelMem *memOrNull, uint32_t elemSize, uint32_t elemAlign, uint32_t capacity);
CelSlotAllocResult _CelSlotPoolAcquire(CelSlotPool *pool, const void *initialValueOrNull);
CelResult          _CelSlotPoolRelease(CelSlotPool *pool, CelRawHandle handle);
void               _CelSlotPoolClear(CelSlotPool *pool);

/* Hot leaf operations: CEL_INLINE so -O2 constant-folds lookups to zero call instructions */
CEL_INLINE bool _CelSlotPoolIsAlive(const CelSlotPool *pool, CelRawHandle handle) {
    if (pool == NULL || handle.id == 0u || handle.generation == 0u || handle.id > pool->highWaterMark) {
        return false;
    }
    const uint32_t idx = handle.id - 1u;
    return pool->alive[idx] != 0u && pool->generations[idx] == handle.generation;
}

CEL_INLINE void *_CelSlotPoolResolve(CelSlotPool *pool, CelRawHandle handle) {
    if (!_CelSlotPoolIsAlive(pool, handle)) {
        return NULL;
    }
    return pool->payloads + ((size_t)(handle.id - 1u) * (size_t)pool->elemStride);
}

CEL_INLINE const void *_CelSlotPoolResolveConst(const CelSlotPool *pool, CelRawHandle handle) {
    if (!_CelSlotPoolIsAlive(pool, handle)) {
        return NULL;
    }
    return pool->payloads + ((size_t)(handle.id - 1u) * (size_t)pool->elemStride);
}

typedef struct CelSlotPoolApi {
    CelResult          (*init)(CelSlotPool *pool, CelMem *memOrNull, uint32_t elemSize, uint32_t elemAlign, uint32_t capacity);
    CelSlotAllocResult (*acquire)(CelSlotPool *pool, const void *initialValueOrNull);
    CelResult          (*release)(CelSlotPool *pool, CelRawHandle handle);
    void               (*clear)(CelSlotPool *pool);
    bool               (*isAlive)(const CelSlotPool *pool, CelRawHandle handle);
    void              *(*resolve)(CelSlotPool *pool, CelRawHandle handle);
    const void        *(*resolveConst)(const CelSlotPool *pool, CelRawHandle handle);
} CelSlotPoolApi;

#define CEL_SLOT_POOL_API_INIT { \
    _CelSlotPoolInit, \
    _CelSlotPoolAcquire, \
    _CelSlotPoolRelease, \
    _CelSlotPoolClear, \
    _CelSlotPoolIsAlive, \
    _CelSlotPoolResolve, \
    _CelSlotPoolResolveConst \
}

static CEL_MAYBE_UNUSED const CelSlotPoolApi _cel_slot_pool_api = CEL_SLOT_POOL_API_INIT;

/* Zone-1 Type-Checked PascalCase Pool Helpers (memOrNull == NULL -> active CelArena) */
#define CelPoolInit(poolPtr, memOrNull, ElemType, cap) \
    _cel_slot_pool_api.init((poolPtr), (memOrNull), (uint32_t)sizeof(ElemType), 16u, (uint32_t)(cap))

#define CelPoolAdd(poolPtr, HandleType, ElemType, valPtr) \
    HandleType##_fromRaw(_cel_slot_pool_api.acquire((poolPtr), (const ElemType *)(valPtr)).handle)

#define CelPoolGet(poolPtr, HandleType, ElemType, h) \
    ((const ElemType *)_cel_slot_pool_api.resolveConst((poolPtr), HandleType##_toRaw((h))))

#define CelPoolGetMut(poolPtr, HandleType, ElemType, h) \
    ((ElemType *)_cel_slot_pool_api.resolve((poolPtr), HandleType##_toRaw((h))))

#define CelPoolFree(poolPtr, HandleType, h) \
    _cel_slot_pool_api.release((poolPtr), HandleType##_toRaw((h)))

#ifdef __cplusplus
}
#endif

#endif /* CELS_CONTAINER_SLOT_POOL_H */
