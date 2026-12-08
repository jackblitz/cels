/** @file slot_pool.c
 * @brief Out-of-line CelSlotPool initialization, free-list slot acquisition,
 *        generation-bumping release, and O(N_used) pool reset.
 */
#include "cels/container/slot_pool.h"

#include <string.h>

static bool _CelPoolIsPow2(uint32_t v) {
    return v != 0u && (v & (v - 1u)) == 0u;
}

static uint32_t _CelNextGeneration(uint32_t gen) {
    return (gen == UINT32_MAX || gen == 0u) ? 1u : (gen + 1u);
}

CelResult _CelSlotPoolInit(
    CelSlotPool *pool,
    CelMem      *memOrNull,
    uint32_t     elemSize,
    uint32_t     elemAlign,
    uint32_t     capacity)
{
    if (pool == NULL) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.slot_pool", cel_source_here(),
            "CelSlotPool.init requires a non-NULL pool pointer");
    }
    memset(pool, 0, sizeof(*pool));

    if (elemSize == 0u || capacity == 0u || capacity == CEL_SLOT_POOL_FREE_END ||
        !_CelPoolIsPow2(elemAlign)) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.slot_pool", cel_source_here(),
            "Invalid CelSlotPool parameters (elemSize=%u, elemAlign=%u, capacity=%u)",
            elemSize, elemAlign, capacity);
    }

    const uint32_t effectiveAlign = (elemAlign < 16u) ? 16u : elemAlign;
    const uint32_t alignMask      = effectiveAlign - 1u;
    if (elemSize > (UINT32_MAX - alignMask)) {
        return CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.slot_pool", cel_source_here(),
            "Element size %u overflows 32-bit stride alignment", elemSize);
    }
    const uint32_t stride = (elemSize + alignMask) & ~alignMask;

    const size_t capSz = (size_t)capacity;
    if (capSz > (SIZE_MAX / (size_t)stride) ||
        capSz > (SIZE_MAX / sizeof(uint32_t))) {
        return CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.slot_pool", cel_source_here(),
            "CelSlotPool capacity %u * stride %u overflows size_t", capacity, stride);
    }

    CelMem *const targetMem = (memOrNull != NULL) ? memOrNull : CelMemory.activeArena();
    if (targetMem == NULL) {
        return CelError.report(
            CEL_ERR_STATE, "cels.slot_pool", cel_source_here(),
            "CelSlotPool.init requires an explicit CelMem or an active CelArena scope");
    }

    const size_t payloadBytes = (size_t)capacity * (size_t)stride;
    const size_t u32Bytes     = (size_t)capacity * sizeof(uint32_t);
    const size_t aliveBytes   = (size_t)capacity * sizeof(uint8_t);

    uint8_t  *const payloads    = (uint8_t *)CelMemory.allocAligned(targetMem, payloadBytes, effectiveAlign);
    uint32_t *const generations = (uint32_t *)CelMemory.allocAligned(targetMem, u32Bytes, 16u);
    uint32_t *const freeNext    = (uint32_t *)CelMemory.allocAligned(targetMem, u32Bytes, 16u);
    uint8_t  *const alive       = (uint8_t *)CelMemory.allocAligned(targetMem, aliveBytes, 16u);

    if (payloads == NULL || generations == NULL || freeNext == NULL || alive == NULL) {
        return CEL_ERR_OUT_OF_MEMORY;
    }

    memset(payloads, 0, payloadBytes);
    memset(generations, 0, u32Bytes);
    memset(freeNext, 0xFF, u32Bytes);
    memset(alive, 0, aliveBytes);

    pool->payloads      = payloads;
    pool->generations   = generations;
    pool->freeNext      = freeNext;
    pool->alive         = alive;
    pool->elemSize      = elemSize;
    pool->elemStride    = stride;
    pool->capacity      = capacity;
    pool->liveCount     = 0u;
    pool->highWaterMark = 0u;
    pool->freeHead      = CEL_SLOT_POOL_FREE_END;
    return CEL_OK;
}

CelSlotAllocResult _CelSlotPoolAcquire(CelSlotPool *pool, const void *initialValueOrNull) {
    CelSlotAllocResult out = { CEL_LITERAL(CelRawHandle, 0u, 0u), NULL };

    if (pool == NULL || pool->payloads == NULL || pool->capacity == 0u) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.slot_pool", cel_source_here(),
            "CelSlotPool.acquire called on NULL or uninitialized pool");
        return out;
    }

    uint32_t idx = CEL_SLOT_POOL_FREE_END;
    if (pool->freeHead != CEL_SLOT_POOL_FREE_END) {
        idx            = pool->freeHead;
        pool->freeHead = pool->freeNext[idx];
        pool->freeNext[idx] = CEL_SLOT_POOL_FREE_END;
        if (pool->generations[idx] == 0u) {
            pool->generations[idx] = 1u;
        }
    } else if (pool->highWaterMark < pool->capacity) {
        idx = pool->highWaterMark++;
        if (pool->generations[idx] == 0u) {
            pool->generations[idx] = 1u;
        }
    } else {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.slot_pool", cel_source_here(),
            "CelSlotPool capacity (%u slots) exhausted", pool->capacity);
        return out;
    }

    uint8_t *const slotPtr = pool->payloads + ((size_t)idx * (size_t)pool->elemStride);
    if (initialValueOrNull != NULL) {
        memset(slotPtr, 0, pool->elemStride);
        memcpy(slotPtr, initialValueOrNull, pool->elemSize);
    } else {
        memset(slotPtr, 0, pool->elemStride);
    }

    pool->alive[idx] = 1u;
    pool->liveCount += 1u;

    out.handle.id         = idx + 1u;
    out.handle.generation = pool->generations[idx];
    out.ptr               = slotPtr;
    return out;
}

CelResult _CelSlotPoolRelease(CelSlotPool *pool, CelRawHandle handle) {
    if (pool == NULL || pool->payloads == NULL) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.slot_pool", cel_source_here(),
            "CelSlotPool.release called on NULL or uninitialized pool");
    }
    if (!_CelSlotPoolIsAlive(pool, handle)) {
        return CelError.report(
            CEL_ERR_NOT_FOUND, "cels.slot_pool", cel_source_here(),
            "Stale, out-of-range, or already-freed handle (id=%u, gen=%u)",
            handle.id, handle.generation);
    }

    const uint32_t idx     = handle.id - 1u;
    uint8_t *const slotPtr = pool->payloads + ((size_t)idx * (size_t)pool->elemStride);

    memset(slotPtr, 0, pool->elemStride);
    pool->alive[idx]       = 0u;
    pool->generations[idx] = _CelNextGeneration(pool->generations[idx]);
    pool->freeNext[idx]    = pool->freeHead;
    pool->freeHead         = idx;
    if (pool->liveCount > 0u) {
        pool->liveCount -= 1u;
    }
    return CEL_OK;
}

void _CelSlotPoolClear(CelSlotPool *pool) {
    if (pool == NULL || pool->payloads == NULL) {
        return;
    }

    for (uint32_t i = 0u; i < pool->highWaterMark; ++i) {
        pool->generations[i] = _CelNextGeneration(pool->generations[i]);
        pool->alive[i]       = 0u;
        pool->freeNext[i]    = CEL_SLOT_POOL_FREE_END;
    }
    if (pool->highWaterMark > 0u) {
        memset(pool->payloads, 0, (size_t)pool->highWaterMark * (size_t)pool->elemStride);
    }

    pool->liveCount     = 0u;
    pool->highWaterMark = 0u;
    pool->freeHead      = CEL_SLOT_POOL_FREE_END;
}
