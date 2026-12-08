/** @file session_slots.c
 * @brief Non-moving session->dataArena allocator, sorted free-hole slot reclamation,
 *        LIFO onDetach / onExit cleanup firing, ordinal-keyed CelSessionBindLifecycle,
 *        and schema-migrating _CelSessionResolveSlot.
 */
#define CELS_NO_KWARGS 1
#include "../state/state_internal.h"

#define CEL_SLOT_ALIGN_UP(sz) (((sz) + 15u) & ~(size_t)15u)

/* Allocates 64B-aligned top-down storage in dataArena for CelStateCell double buffers. */
void *_CelSessionAllocDataHigh(CelSession *s, size_t sizeBytes) {
    if (s == NULL || sizeBytes == 0u) {
        return NULL;
    }
    const size_t aligned = (sizeBytes + 63u) & ~(size_t)63u;
    if (aligned > (size_t)(s->dataGapEnd - s->dataGapStart)) {
        (void)CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.session", cel_source_here(),
            "Session dataArena exhausted allocating %zu bytes (gap: %u..%u)",
            aligned, s->dataGapStart, s->dataGapEnd);
        return NULL;
    }
    s->dataGapEnd -= (uint32_t)aligned;
    return &s->dataArena[s->dataGapEnd];
}

static void _CelRefreshDataGapStart(CelSession *s) {
    if (s->slotCount == 0u) {
        s->dataGapStart = 0u;
        return;
    }
    const CelSlotEntry *const last = &s->slots[s->slotCount - 1u];
    s->dataGapStart = last->arenaOffset + last->alignedSize;
}

static CelSlotEntry *_CelInsertSlotBytes(
    CelSession *s,
    uint32_t    groupId,
    uint16_t    slotOrdinal,
    uint64_t    pathKey,
    uint64_t    typeId,
    uint64_t    schemaHash,
    size_t      userSize,
    uint16_t    flags)
{
    if (s->slotCount >= s->maxSlots) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.session", cel_source_here(),
            "Slot table capacity (%u) exhausted", s->maxSlots);
        return NULL;
    }

    const size_t rawSize     = (userSize > 0u) ? userSize : 1u;
    const size_t alignedSize = CEL_SLOT_ALIGN_UP(rawSize);

    /* Fast append at end, or first-fit free-hole scan across sorted s->slots[] */
    uint32_t offset    = 0u;
    uint32_t insertion = 0u;
    if (s->slotCount > 0u) {
        const CelSlotEntry *const last = &s->slots[s->slotCount - 1u];
        if ((last->arenaOffset + last->alignedSize) == s->dataGapStart &&
            (alignedSize <= (size_t)(s->dataGapEnd - s->dataGapStart))) {
            offset    = s->dataGapStart;
            insertion = s->slotCount;
        } else {
            while (insertion < s->slotCount) {
                const CelSlotEntry *const next = &s->slots[insertion];
                if ((size_t)offset + alignedSize <= (size_t)next->arenaOffset) {
                    break;
                }
                offset = next->arenaOffset + next->alignedSize;
                ++insertion;
            }
        }
    }

    if ((size_t)offset + alignedSize > (size_t)s->dataGapEnd) {
        (void)CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.session", cel_source_here(),
            "Slot dataArena exhausted requesting %zu bytes (used=%u, high=%u)",
            alignedSize, s->dataGapStart, s->dataGapEnd);
        return NULL;
    }

    if (insertion < s->slotCount) {
        memmove(&s->slots[insertion + 1u],
                &s->slots[insertion],
                (size_t)(s->slotCount - insertion) * sizeof(CelSlotEntry));
    }

    s->slots[insertion] = (CelSlotEntry){
        pathKey,
        typeId,
        schemaHash,
        groupId,
        offset,
        (uint32_t)alignedSize,
        (uint32_t)userSize,
        slotOrdinal,
        flags,
        0u
    };
    s->slotCount += 1u;
    _CelRefreshDataGapStart(s);
    return &s->slots[insertion];
}

static CelSlotEntry *_CelFindGroupSlot(CelSession *s, uint32_t groupId, uint16_t slotOrdinal, uint32_t *outIdx) {
    if (s->slotCount == 0u) {
        return NULL;
    }
    uint32_t start = s->slotSearchHint;
    if (start >= s->slotCount) {
        start = 0u;
    }
    for (uint32_t i = 0u; i < s->slotCount; ++i) {
        uint32_t idx = start + i;
        if (idx >= s->slotCount) {
            idx -= s->slotCount;
        }
        CelSlotEntry *const slot = &s->slots[idx];
        if (slot->groupId == groupId && slot->slotOrdinal == slotOrdinal) {
            s->slotSearchHint = idx + 1u;
            if (outIdx != NULL) {
                *outIdx = idx;
            }
            return slot;
        }
    }
    return NULL;
}

void *_CelSessionAllocSlotFixed(
    CelSession *s,
    uint32_t    groupId,
    uint16_t    specialOrdinal,
    size_t      sizeBytes,
    bool       *outWasCreated)
{
    if (outWasCreated != NULL) {
        *outWasCreated = false;
    }
    if (s == NULL || sizeBytes == 0u) {
        return NULL;
    }
    uint32_t slotIdx = 0u;
    CelSlotEntry *existing = _CelFindGroupSlot(s, groupId, specialOrdinal, &slotIdx);
    if (existing != NULL) {
        if (existing->alignedSize >= sizeBytes) {
            existing->userSize = (uint32_t)sizeBytes;
            return &s->dataArena[existing->arenaOffset];
        }
        /* Reclaim undersized special slot before inserting resized replacement */
        s->slotCount -= 1u;
        memmove(&s->slots[slotIdx],
                &s->slots[slotIdx + 1u],
                (size_t)(s->slotCount - slotIdx) * sizeof(CelSlotEntry));
        _CelRefreshDataGapStart(s);
    }

    CelSlotEntry *const created = _CelInsertSlotBytes(
        s, groupId, specialOrdinal, 0u, 0u, (uint64_t)sizeBytes, sizeBytes, 0u);
    if (created == NULL) {
        return NULL;
    }
    memset(&s->dataArena[created->arenaOffset], 0, sizeBytes);
    if (outWasCreated != NULL) {
        *outWasCreated = true;
    }
    return &s->dataArena[created->arenaOffset];
}

void _CelFireExitHooksForGroup(CelSession *s, uint32_t groupId, uint32_t childCount) {
    for (uint32_t i = 0u; i < s->cleanupCount; ++i) {
        if (s->cleanups[i].groupId == groupId && s->cleanups[i].exitFn != NULL) {
            s->cleanups[i].exitFn(childCount, s->cleanups[i].instance, s);
        }
    }
}

void _CelFireCleanupsForGroup(CelSession *s, uint32_t groupId) {
    s->lifecycleHookDepth += 1u;
    for (uint32_t i = s->cleanupCount; i > 0u; --i) {
        const uint32_t idx = i - 1u;
        if (s->cleanups[idx].groupId == groupId) {
            void (*const fn)(void *, CelSession *) = s->cleanups[idx].detachFn;
            void *const  inst                      = s->cleanups[idx].instance;
            s->cleanupCount -= 1u;
            memmove(&s->cleanups[idx],
                    &s->cleanups[idx + 1u],
                    (size_t)(s->cleanupCount - idx) * sizeof(CelCleanupHook));
            if (fn != NULL) {
                fn(inst, s);
            }
        }
    }
    if (s->lifecycleHookDepth > 0u) {
        s->lifecycleHookDepth -= 1u;
    }
}

void _CelReleaseSlotsForGroup(CelSession *s, uint32_t groupId) {
    for (uint32_t i = 0u; i < s->slotCount;) {
        if (s->slots[i].groupId != groupId) {
            ++i;
            continue;
        }
        s->slotCount -= 1u;
        memmove(&s->slots[i],
                &s->slots[i + 1u],
                (size_t)(s->slotCount - i) * sizeof(CelSlotEntry));
    }
    _CelRefreshDataGapStart(s);
}

void _CelTrimTrailingSlotsForGroup(CelSession *s, uint32_t groupId, uint16_t usedSlotCount) {
    for (uint32_t i = 0u; i < s->slotCount;) {
        const CelSlotEntry *const slot = &s->slots[i];
        if (slot->groupId == groupId &&
            slot->slotOrdinal >= usedSlotCount &&
            slot->slotOrdinal < CEL_SLOT_ORD_PROVIDER) {
            s->slotCount -= 1u;
            memmove(&s->slots[i],
                    &s->slots[i + 1u],
                    (size_t)(s->slotCount - i) * sizeof(CelSlotEntry));
            continue;
        }
        ++i;
    }
    _CelRefreshDataGapStart(s);
}

void CelSessionBindLifecycle(
    CelSession *s,
    void       *instance,
    void      (*onAttachFn)(void *instance, CelSession *session),
    void      (*onExitFn)(uint32_t childCount, void *instance, CelSession *session),
    void      (*onDetachFn)(void *instance, CelSession *session))
{
    if (s == NULL || s->currentDepth == 0u) {
        return;
    }
    const CelSlotGroup *const group = _CelGroupAt(s, s->currentGroupIndex);
    const uint32_t            gid   = (uint32_t)group->userData;
    const uint64_t            key   = group->key;
    const uint16_t            ord   = s->currentCleanupOrdinal++;

    if ((group->flags & CEL_GROUP_FLAG_FRESH_MOUNT) == 0u) {
        for (uint32_t i = 0u; i < s->cleanupCount; ++i) {
            if (s->cleanups[i].groupId == gid && s->cleanups[i].hookOrdinal == ord) {
                s->cleanups[i].groupKey = key;
                s->cleanups[i].instance = instance;
                s->cleanups[i].exitFn   = onExitFn;
                s->cleanups[i].detachFn = onDetachFn;
                return;
            }
        }
    }

    if (s->cleanupCount >= s->maxCleanups) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.lifecycle", cel_source_here(),
            "Cleanup hook capacity (%u) exhausted", s->maxCleanups);
        return;
    }

    s->cleanups[s->cleanupCount++] = (CelCleanupHook){
        key, instance, onExitFn, onDetachFn, gid, ord, 0u
    };

    if ((group->flags & CEL_GROUP_FLAG_FRESH_MOUNT) != 0u && onAttachFn != NULL) {
        s->lifecycleHookDepth += 1u;
        onAttachFn(instance, s);
        if (s->lifecycleHookDepth > 0u) {
            s->lifecycleHookDepth -= 1u;
        }
    }
}

void *_CelSessionResolveSlot(
    CelSession            *s,
    uint64_t               typeId,
    size_t                 size,
    const void            *initVal,
    const CelStructSchema *schema,
    void                 (*detachFn)(void *slotPtr, CelSession *session))
{
    if (s == NULL) {
        s = CelSessionCurrent();
    }
    assert(s != NULL && s->currentDepth > 0u && "cel_remember called outside an active composable");
    if (s == NULL || s->currentDepth == 0u) {
        return NULL;
    }

    const CelSlotGroup *const group = _CelGroupAt(s, s->currentGroupIndex);
    const uint32_t            gid   = (uint32_t)group->userData;
    const uint16_t            ord   = s->currentSlotOrdinal++;
    const uint64_t            path  = _CelSessionComputePathKey(s, CEL_PATH_DOMAIN_SLOT, ord);
    const uint64_t            hash  = (schema != NULL) ? CelSchema.computeLayoutHash(schema) : (uint64_t)size;
    const uint16_t            flags = (uint16_t)(
        ((schema != NULL) ? CEL_STATE_FLAG_HAS_SCHEMA : 0u) |
        (CelSchema.hasPointerFields(schema) ? CEL_STATE_FLAG_HAS_POINTERS : CEL_STATE_FLAG_POD));

    uint32_t      foundIdx = 0u;
    CelSlotEntry *existing = _CelFindGroupSlot(s, gid, ord, &foundIdx);
    if (existing != NULL) {
        if (existing->typeId == typeId &&
            existing->userSize == (uint32_t)size &&
            existing->schemaHash == hash) {
            void *const ptr = &s->dataArena[existing->arenaOffset];
            if (detachFn != NULL) {
                CelSessionBindLifecycle(s, ptr, NULL, NULL, detachFn);
            }
            return ptr;
        }

        /* Single-slot in-place migration without disturbing sibling slots */
        const uint32_t oldOffset = existing->arenaOffset;
        const uint32_t oldSize   = existing->userSize;
        const uint64_t oldType   = existing->typeId;

        if (CEL_SLOT_ALIGN_UP(size > 0u ? size : 1u) <= existing->alignedSize) {
            uint8_t tempOld[512];
            uint8_t *oldCopy = (oldSize <= sizeof(tempOld))
                                   ? tempOld
                                   : (uint8_t *)_CelSessionAllocDataHigh(s, oldSize);
            if (oldCopy != NULL && oldSize > 0u) {
                memcpy(oldCopy, &s->dataArena[oldOffset], oldSize);
            }
            _CelStateMigrateBuffer(
                s, path, oldType, oldCopy, oldSize, NULL,
                typeId, &s->dataArena[oldOffset], size, schema, initVal, flags);
            existing->typeId     = typeId;
            existing->userSize   = (uint32_t)size;
            existing->schemaHash = hash;
            existing->flags      = flags;
            void *const ptr = &s->dataArena[oldOffset];
            if (detachFn != NULL) {
                CelSessionBindLifecycle(s, ptr, NULL, NULL, detachFn);
            }
            return ptr;
        }

        s->slotCount -= 1u;
        memmove(&s->slots[foundIdx],
                &s->slots[foundIdx + 1u],
                (size_t)(s->slotCount - foundIdx) * sizeof(CelSlotEntry));
        _CelRefreshDataGapStart(s);

        CelSlotEntry *const grown = _CelInsertSlotBytes(s, gid, ord, path, typeId, hash, size, flags);
        if (grown == NULL) {
            return NULL;
        }
        void *const newPtr = &s->dataArena[grown->arenaOffset];
        _CelStateMigrateBuffer(
            s, path, oldType, &s->dataArena[oldOffset], oldSize, NULL,
            typeId, newPtr, size, schema, initVal, flags);
        if (detachFn != NULL) {
            CelSessionBindLifecycle(s, newPtr, NULL, NULL, detachFn);
        }
        return newPtr;
    }

    CelSlotEntry *const created = _CelInsertSlotBytes(s, gid, ord, path, typeId, hash, size, flags);
    if (created == NULL) {
        return NULL;
    }
    void *const ptr = &s->dataArena[created->arenaOffset];
    _CelSeedStateDefaults(ptr, size, initVal, schema);
    if (detachFn != NULL) {
        CelSessionBindLifecycle(s, ptr, NULL, NULL, detachFn);
    }
    return ptr;
}

bool CelLifecycleRequireScope(const CelLifecycleCtx *ctx, const char *file, uint32_t line) {
    if (ctx == NULL || ctx->session == NULL || ctx->session->magic != CEL_SESSION_MAGIC) {
        (void)CelError.report(
            CEL_ERR_STATE, "cels.lifecycle",
            CEL_LITERAL(CelSourceLoc, file, line, 0u),
            "Lifecycle clause invoked outside an active CelComposition/CelComposable/CelLifecycle");
        return false;
    }
    return true;
}
