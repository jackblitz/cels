/** @file state_registry.c
 * @brief Double-buffered CelStateCell allocation, inactive slot reclamation,
 *        CelData default seeding, pointer-validated Cel.State.watch,
 *        cel_mutate back-buffer staging, and memcmp-guarded dirty publication.
 */
#define CELS_NO_KWARGS 1
#include "state_internal.h"
#include "../platform/thread_internal.h"

void _CelSeedStateDefaults(
    void                  *dst,
    size_t                 size,
    const void            *initVal,
    const CelStructSchema *schema)
{
    if (dst == NULL || size == 0u) {
        return;
    }
    if (initVal != NULL) {
        memcpy(dst, initVal, size);
    } else if (schema != NULL && schema->defaultValue != NULL && schema->size == size) {
        memcpy(dst, schema->defaultValue, size);
    } else {
        memset(dst, 0, size);
    }
}

static CelStateCell *_CelFindActiveStateByPath(CelSession *session, uint64_t pathKey) {
    if (session == NULL || pathKey == 0u) {
        return NULL;
    }
    for (uint32_t i = 0u; i < session->stateCellCount; ++i) {
        CelStateCell *const cell = &session->stateCells[i];
        if (cell->inUse && cell->pathKey == pathKey) {
            return cell;
        }
    }
    return NULL;
}

static void _CelStateSlotCleanup(void *slotPtr, CelSession *session) {
    if (slotPtr == NULL || session == NULL) {
        return;
    }
    const uint64_t pathKey = *(const uint64_t *)slotPtr;
    if (pathKey == 0u) {
        return;
    }
    CelStateCell *const cell = _CelFindActiveStateByPath(session, pathKey);
    if (cell != NULL) {
        if (cell->frontBuffer != NULL) {
            CelStateHeader *const hdr =
                (CelStateHeader *)((uint8_t *)cell->frontBuffer - sizeof(CelStateHeader));
            hdr->magic = 0u;
        }
        cell->inUse        = false;
        cell->isDirty      = false;
        cell->watcherCount = 0u;
    }
}

static CelStateCell *_CelAcquireInactiveOrNewCell(
    CelSession *session,
    uint64_t    pathKey,
    size_t      size)
{
    CelStateCell *samePathReuse = NULL;
    CelStateCell *fitReuse      = NULL;
    CelStateCell *anyReuse      = NULL;

    for (uint32_t i = 0u; i < session->stateCellCount; ++i) {
        CelStateCell *const cand = &session->stateCells[i];
        if (cand->inUse) {
            continue;
        }
        if (cand->pathKey == pathKey && cand->capacity >= (uint32_t)size) {
            samePathReuse = cand;
            break;
        }
        if (fitReuse == NULL && cand->capacity >= (uint32_t)size) {
            fitReuse = cand;
        }
        if (anyReuse == NULL) {
            anyReuse = cand;
        }
    }

    if (samePathReuse != NULL) {
        return samePathReuse;
    }
    if (fitReuse != NULL) {
        return fitReuse;
    }
    if (anyReuse != NULL) {
        return anyReuse;
    }

    if (session->stateCellCount >= session->maxStates) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.state", cel_source_here(),
            "Session state cell capacity (%u) exhausted", session->maxStates);
        return NULL;
    }
    return &session->stateCells[session->stateCellCount++];
}

void *CelStateResolveInstance(
    CelSession            *session,
    uint64_t               typeId,
    size_t                 size,
    const void            *initVal,
    const CelStructSchema *schema)
{
    if (session == NULL) {
        session = CelSessionCurrent();
    }
    assert(session != NULL && "cel_state called outside of an active CelSession");
    assert(session->currentDepth > 0u && "cel_state must be called inside a CelComposition or CelComposable");
    if (session == NULL || session->currentDepth == 0u || size == 0u) {
        return NULL;
    }

    const uint16_t ord = session->currentStateOrdinal++;
    uint64_t       pathKey = _CelSessionComputePathKey(session, CEL_PATH_DOMAIN_STATE, ord);
    if (pathKey == 0u) {
        pathKey = 1u;
    }

    /* Bind 8-byte pathKey slot in the owning group so LIFO unmount retires the state cell */
    uint64_t *const slotPath = (uint64_t *)_CelSessionResolveSlot(
        session, CEL_ID("_cel_state_ref"), sizeof(uint64_t), &pathKey, NULL, _CelStateSlotCleanup);
    if (slotPath == NULL) {
        return NULL;
    }
    *slotPath = pathKey;

    const uint64_t effTypeId = (typeId != 0u)
                                   ? typeId
                                   : ((schema != NULL) ? CelSchema.typeId(schema) : (uint64_t)size);
    const uint64_t schemaHash = (schema != NULL)
                                    ? CelSchema.computeLayoutHash(schema)
                                    : (uint64_t)size;
    const uint32_t flags =
        ((schema != NULL) ? (uint32_t)CEL_STATE_FLAG_HAS_SCHEMA : 0u) |
        (CelSchema.hasPointerFields(schema)
             ? (uint32_t)CEL_STATE_FLAG_HAS_POINTERS
             : (uint32_t)CEL_STATE_FLAG_POD);

    /* 1. Fast path: existing active cell at pathKey */
    CelStateCell *const existing = _CelFindActiveStateByPath(session, pathKey);
    if (existing != NULL) {
        if (existing->typeId == effTypeId &&
            existing->size == (uint32_t)size &&
            existing->schemaHash == schemaHash) {
            /* Refresh schema pointer every evaluated pass to avoid stale .rodata pointers */
            existing->schema = schema;
            existing->flags  = flags;
            return existing->frontBuffer;
        }
        return _CelStateMigrateActiveCell(
            session, existing, effTypeId, size, schemaHash, flags, initVal, schema);
    }

    /* 2. Reuse retired cell or allocate a fresh slot in stateCells[] */
    CelStateCell *const cell = _CelAcquireInactiveOrNewCell(session, pathKey, size);
    if (cell == NULL) {
        return NULL;
    }

    if (cell->frontBuffer == NULL || cell->backBuffer == NULL || cell->capacity < (uint32_t)size) {
        uint8_t *const frontRaw =
            (uint8_t *)_CelSessionAllocDataHigh(session, sizeof(CelStateHeader) + size);
        void *const back = _CelSessionAllocDataHigh(session, size);
        if (frontRaw == NULL || back == NULL) {
            return NULL;
        }
        cell->frontBuffer = frontRaw + sizeof(CelStateHeader);
        cell->backBuffer  = back;
        cell->capacity    = (uint32_t)size;
    }

    CelStateHeader *const hdr =
        (CelStateHeader *)((uint8_t *)cell->frontBuffer - sizeof(CelStateHeader));
    hdr->session = session;
    hdr->pathKey = pathKey;
    hdr->typeId  = effTypeId;
    hdr->magic   = CEL_STATE_MAGIC;
    hdr->size    = (uint32_t)size;

    _CelSeedStateDefaults(cell->frontBuffer, size, initVal, schema);
    memcpy(cell->backBuffer, cell->frontBuffer, size);

    if (cell->cellId == 0u) {
        cell->cellId = (uint64_t)(cell - session->stateCells) + 1u;
    }
    cell->pathKey      = pathKey;
    cell->typeId       = effTypeId;
    cell->schemaHash   = schemaHash;
    cell->schema       = schema;
    cell->size         = (uint32_t)size;
    cell->flags        = flags;
    cell->watcherCount = 0u;
    cell->isDirty      = false;
    cell->inUse        = true;
    return cell->frontBuffer;
}

const void *CelStateWatchInstance(CelSession *session, const void *ptr) {
    if (ptr == NULL) {
        return NULL;
    }
    if (session == NULL) {
        session = CelSessionCurrent();
    }
    if (session == NULL || session->magic != CEL_SESSION_MAGIC ||
        session != CelSessionCurrent() ||
        session->owningThreadToken != _CelPlatformCurrentThreadToken() ||
        !session->isRecomposing || !_CelSessionIsGroupActive(session)) {
        (void)CelError.report(
            CEL_ERR_STATE, "cels.state", cel_source_here(),
            "Cel.State.watch requires an active composable in the current session on its owning thread");
        return NULL;
    }

    /* Bounded registry scan: never dereferences ptr or memory preceding ptr! */
    CelStateCell *cell = NULL;
    for (uint32_t i = 0u; i < session->stateCellCount; ++i) {
        CelStateCell *const candidate = &session->stateCells[i];
        if (candidate->inUse && candidate->frontBuffer == ptr) {
            cell = candidate;
            break;
        }
    }
    if (cell == NULL) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.state", cel_source_here(),
            "Cel.State.watch requires a live state frontBuffer pointer owned by the active session");
        return NULL;
    }

    const CelSlotGroup *const group = _CelGroupAt(session, session->currentGroupIndex);
    if (group == NULL || group->userData == 0u) {
        (void)CelError.report(
            CEL_ERR_STATE, "cels.state", cel_source_here(),
            "Cel.State.watch requires a mounted composable group");
        return NULL;
    }

    const uint64_t watcherId = group->userData;
    for (uint16_t i = 0u; i < cell->watcherCount; ++i) {
        if (cell->watcherKeys[i] == watcherId) {
            return cell->frontBuffer;
        }
    }
    if (cell->watcherCount >= CEL_MAX_WATCHERS) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.state", cel_source_here(),
            "Cel.State.watch watcher capacity (%u) exhausted", (unsigned)CEL_MAX_WATCHERS);
        return NULL;
    }

    cell->watcherKeys[cell->watcherCount++] = watcherId;
    return cell->frontBuffer;
}

const void *CelStateWatchAmbient(const void *state) {
    return CelStateWatchInstance(CelSessionCurrent(), state);
}

void *CelStateMutateInstance(void *ptr) {
    if (ptr == NULL) {
        return NULL;
    }
    const CelStateHeader *const hdr =
        (const CelStateHeader *)((const uint8_t *)ptr - sizeof(CelStateHeader));
    if (hdr->magic != CEL_STATE_MAGIC || hdr->session == NULL ||
        hdr->session->magic != CEL_SESSION_MAGIC) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.state", cel_source_here(),
            "cel_mutate called on an invalid or retired state pointer");
        return NULL;
    }

    CelSession *const s = hdr->session;
    const bool forbiddenRenderMutation =
        (s->isRecomposing && !s->isExecutingTask &&
         s->eventHandlerDepth == 0u && s->lifecycleHookDepth == 0u);
    assert(!forbiddenRenderMutation &&
           "cel_mutate cannot be called directly inside a CelComposition or CelComposable render body");
    if (forbiddenRenderMutation) {
        (void)CelError.report(
            CEL_ERR_STATE, "cels.state", cel_source_here(),
            "cel_mutate is forbidden during pure composable render evaluation");
        return NULL;
    }

    CelStateCell *const cell = _CelFindActiveStateByPath(s, hdr->pathKey);
    if (cell == NULL || cell->frontBuffer != ptr) {
        (void)CelError.report(
            CEL_ERR_STATE, "cels.state", cel_source_here(),
            "cel_mutate target state cell is no longer active");
        return NULL;
    }

    cell->isDirty = true;
    return cell->backBuffer;
}

uint32_t _CelStatePublishDirty(CelSession *session) {
    if (session == NULL) {
        return 0u;
    }
    uint32_t published = 0u;
    for (uint32_t i = 0u; i < session->stateCellCount; ++i) {
        CelStateCell *const cell = &session->stateCells[i];
        if (!cell->inUse || !cell->isDirty) {
            continue;
        }
        cell->isDirty = false;
        if (cell->size > 0u && memcmp(cell->frontBuffer, cell->backBuffer, cell->size) != 0) {
            memcpy(cell->frontBuffer, cell->backBuffer, cell->size);
            for (uint16_t w = 0u; w < cell->watcherCount; ++w) {
                _CelSessionInvalidateKeyImmediate(session, cell->watcherKeys[w]);
            }
            ++published;
        }
    }
    return published;
}

void _CelStateUnsubscribeKey(CelSession *session, uint64_t groupIdOrKey) {
    if (session == NULL || groupIdOrKey == 0u) {
        return;
    }
    for (uint32_t i = 0u; i < session->stateCellCount; ++i) {
        CelStateCell *const cell = &session->stateCells[i];
        if (!cell->inUse) {
            continue;
        }
        for (uint16_t j = 0u; j < cell->watcherCount;) {
            if (cell->watcherKeys[j] == groupIdOrKey) {
                cell->watcherCount -= 1u;
                memmove(&cell->watcherKeys[j],
                        &cell->watcherKeys[j + 1u],
                        (size_t)(cell->watcherCount - j) * sizeof(cell->watcherKeys[0]));
            } else {
                ++j;
            }
        }
    }
}
