/** @file state_migration.c
 * @brief Deterministic structural pathKey hashing, automatic CelSchema field-by-field
 *        state migration, CelStateMigrateFn hook dispatch, Cel.Session.visitStates,
 *        and schema-validated Cel.Session.hydrateState.
 */
#define CELS_NO_KWARGS 1
#include "state_internal.h"

uint64_t _CelHashMix64(uint64_t seed, uint64_t word) {
    uint64_t h = seed ^ word;
    h *= 1099511628211ULL;
    h ^= (h >> 32u);
    return h;
}

uint64_t _CelSessionComputePathKey(
    const CelSession *session,
    uint64_t          domainTag,
    uint16_t          localOrdinal)
{
    if (session == NULL || session->currentDepth == 0u) {
        return 1ULL;
    }
    const uint64_t groupPath = session->pathKeyStack[session->currentDepth - 1u];
    uint64_t       h         = _CelHashMix64(groupPath, domainTag);
    h                        = _CelHashMix64(h, (uint64_t)localOrdinal);
    return (h == 0ULL) ? 1ULL : h;
}

void _CelStateMigrateBuffer(
    const CelSession      *session,
    uint64_t               pathKey,
    uint64_t               oldTypeId,
    const void            *oldBytes,
    size_t                 oldSize,
    const CelStructSchema *oldSchema,
    uint64_t               newTypeId,
    void                  *newBytes,
    size_t                 newSize,
    const CelStructSchema *newSchema,
    const void            *initVal,
    uint32_t               newFlags)
{
    /* 1. Always seed destination with clean new defaults (zeroes padding & new fields) */
    _CelSeedStateDefaults(newBytes, newSize, initVal, newSchema);

    /* 2. Never cross-copy fields across distinct nominal types */
    if (oldTypeId != newTypeId || oldBytes == NULL || oldSize == 0u || newBytes == NULL || newSize == 0u) {
        return;
    }

    /* 3. Automatic field-by-field migration via CelSchema when both schemas exist */
    uint32_t autoCount = 0u;
    if (oldSchema != NULL && newSchema != NULL) {
        autoCount = CelSchema.migrateFields(oldSchema, oldBytes, newSchema, newBytes);
    }

    /* 4. Optional user / engine migration hook can transform or reject migration */
    if (session != NULL && session->migrateHook != NULL) {
        const CelStateMigrateContext ctx = {
            pathKey,
            newTypeId,
            oldBytes,
            oldSize,
            oldSchema,
            newBytes,
            newSize,
            newSchema,
            autoCount,
            newFlags
        };
        if (!session->migrateHook(&ctx, session->migrateUserData)) {
            _CelSeedStateDefaults(newBytes, newSize, initVal, newSchema);
        }
    }
}

void *_CelStateMigrateActiveCell(
    CelSession            *session,
    CelStateCell          *cell,
    uint64_t               newTypeId,
    size_t                 newSize,
    uint64_t               newSchemaHash,
    uint32_t               newFlags,
    const void            *initVal,
    const CelStructSchema *newSchema)
{
    if (session == NULL || cell == NULL || newSize == 0u) {
        return NULL;
    }

    uint8_t *const newFrontRaw =
        (uint8_t *)_CelSessionAllocDataHigh(session, sizeof(CelStateHeader) + newSize);
    void *const newBack = _CelSessionAllocDataHigh(session, newSize);
    if (newFrontRaw == NULL || newBack == NULL) {
        return NULL;
    }

    CelStateHeader *const newHdr = (CelStateHeader *)(void *)newFrontRaw;
    newHdr->session = session;
    newHdr->pathKey = cell->pathKey;
    newHdr->typeId  = newTypeId;
    newHdr->magic   = CEL_STATE_MAGIC;
    newHdr->size    = (uint32_t)newSize;

    void *const newFront = newFrontRaw + sizeof(CelStateHeader);

    _CelStateMigrateBuffer(
        session,
        cell->pathKey,
        cell->typeId,
        cell->frontBuffer,
        (size_t)cell->size,
        cell->schema,
        newTypeId,
        newFront,
        newSize,
        newSchema,
        initVal,
        newFlags);

    memcpy(newBack, newFront, newSize);

    /* Retire old header sentinel so stale pre-resize pointers fail cel_mutate cleanly */
    if (cell->frontBuffer != NULL) {
        CelStateHeader *const oldHdr =
            (CelStateHeader *)((uint8_t *)cell->frontBuffer - sizeof(CelStateHeader));
        oldHdr->magic = 0u;
    }

    cell->typeId      = newTypeId;
    cell->schemaHash  = newSchemaHash;
    cell->schema      = newSchema;
    cell->frontBuffer = newFront;
    cell->backBuffer  = newBack;
    cell->size        = (uint32_t)newSize;
    cell->capacity    = (uint32_t)newSize;
    cell->flags       = newFlags;
    cell->isDirty     = false;

    for (uint16_t i = 0u; i < cell->watcherCount; ++i) {
        _CelSessionInvalidateKeyImmediate(session, cell->watcherKeys[i]);
    }
    return newFront;
}

void _CelSessionSetMigrateHook(CelSession *session, CelStateMigrateFn hook, void *userData) {
    if (session == NULL || session->magic != CEL_SESSION_MAGIC) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.session", cel_source_here(),
            "Cel.Session.setMigrateHook requires an initialized CelSession");
        return;
    }
    session->migrateHook     = hook;
    session->migrateUserData = userData;
}

uint32_t _CelSessionVisitStates(
    const CelSession *session,
    CelStateVisitFn   visitor,
    void             *userData)
{
    if (session == NULL || session->magic != CEL_SESSION_MAGIC || visitor == NULL) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.session", cel_source_here(),
            "Cel.Session.visitStates requires an initialized CelSession and non-NULL visitor");
        return 0u;
    }

    uint32_t visited = 0u;
    for (uint32_t i = 0u; i < session->stateCellCount; ++i) {
        const CelStateCell *const cell = &session->stateCells[i];
        if (!cell->inUse || cell->frontBuffer == NULL) {
            continue;
        }
        const CelStateView view = {
            cell->cellId,
            cell->pathKey,
            cell->typeId,
            cell->schemaHash,
            (size_t)cell->size,
            cell->schema,
            cell->frontBuffer,
            cell->flags,
            0u
        };
        ++visited;
        if (!visitor(&view, userData)) {
            break;
        }
    }
    return visited;
}

CelResult _CelSessionHydrateState(
    CelSession *session,
    uint64_t    pathKey,
    uint64_t    typeId,
    CelBytes    payload)
{
    if (session == NULL || session->magic != CEL_SESSION_MAGIC ||
        pathKey == 0u || (payload.data == NULL && payload.length > 0u)) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.session", cel_source_here(),
            "Cel.Session.hydrateState received invalid session, pathKey, or payload");
    }

    if (session->isRecomposing && !session->isExecutingTask &&
        session->eventHandlerDepth == 0u && session->lifecycleHookDepth == 0u) {
        return CelError.report(
            CEL_ERR_STATE, "cels.session", cel_source_here(),
            "Cel.Session.hydrateState cannot be called during pure composable render evaluation");
    }

    CelStateCell *cell = NULL;
    for (uint32_t i = 0u; i < session->stateCellCount; ++i) {
        if (session->stateCells[i].inUse && session->stateCells[i].pathKey == pathKey) {
            cell = &session->stateCells[i];
            break;
        }
    }
    if (cell == NULL) {
        return CelError.report(
            CEL_ERR_NOT_FOUND, "cels.session", cel_source_here(),
            "Cel.Session.hydrateState found no active state cell for pathKey=0x%016llx",
            (unsigned long long)pathKey);
    }

    if (cell->typeId != typeId || (size_t)cell->size != payload.length) {
        return CelError.report(
            CEL_ERR_SCHEMA, "cels.session", cel_source_here(),
            "Cel.Session.hydrateState schema mismatch (expected type=0x%016llx size=%u, got type=0x%016llx size=%zu)",
            (unsigned long long)cell->typeId, cell->size,
            (unsigned long long)typeId, payload.length);
    }

    if ((cell->flags & (uint32_t)CEL_STATE_FLAG_HAS_POINTERS) != 0u) {
        return CelError.report(
            CEL_ERR_UNSUPPORTED, "cels.session", cel_source_here(),
            "Cel.Session.hydrateState refuses raw byte hydration on pointer-bearing state");
    }

    if (cell->schema != NULL) {
        const CelResult vr = CelSchema.validateValue(cell->schema, payload.data, payload.length);
        if (vr != CEL_OK) {
            return vr;
        }
    }

    if (payload.length > 0u) {
        memcpy(cell->backBuffer, payload.data, payload.length);
    }
    cell->isDirty = true;
    for (uint16_t i = 0u; i < cell->watcherCount; ++i) {
        _CelSessionInvalidateKeyImmediate(session, cell->watcherKeys[i]);
    }
    return CEL_OK;
}
