/** @file session_context.c
 * @brief Slot-pinned value-copied CelProvider / cel_context ambient stack,
 *        declarative cel_has component set reconciliation, and session userData/hooks.
 */
#define CELS_NO_KWARGS 1
#include "session_internal.h"

/* ============================================================================
 * Slot-Pinned Ambient Context (CelProvider & cel_context)
 * ============================================================================ */

bool CelProviderEnter(CelSession *s, CelId typeId, const void *valueBytes, size_t size) {
    if (s == NULL) {
        s = CelSessionCurrent();
    }
    if (s == NULL || typeId == 0u || valueBytes == NULL || size == 0u) {
        return false;
    }

    const CelId providerKey = CelKeyIndex(0x50524F5649444552ULL /* 'PROVIDER' */, typeId);
    if (!_CelSessionEnterKeyScope(s, providerKey)) {
        return false;
    }

    CelSlotGroup *const g   = _CelGroupAt(s, s->currentGroupIndex);
    const uint32_t      gid = (uint32_t)g->userData;
    const size_t        recBytes = sizeof(CelProviderRecord) + size;

    bool created = false;
    uint8_t *const slotBytes = (uint8_t *)_CelSessionAllocSlotFixed(
        s, gid, CEL_SLOT_ORD_PROVIDER, recBytes, &created);
    if (slotBytes == NULL) {
        return true;
    }

    CelProviderRecord *const hdr     = (CelProviderRecord *)(void *)slotBytes;
    uint8_t *const           payload = slotBytes + sizeof(CelProviderRecord);

    if (created || hdr->typeId != typeId || hdr->size != (uint32_t)size) {
        hdr->typeId = typeId;
        hdr->size   = (uint32_t)size;
        memcpy(payload, valueBytes, size);
    } else if (memcmp(payload, valueBytes, size) != 0) {
        memcpy(payload, valueBytes, size);
        /* Provided context value changed -> invalidate all mounted descendants! */
        _CelInvalidateGroupDescendants(s, s->currentGroupIndex);
    }

    g->flags |= (uint16_t)CEL_GROUP_FLAG_PROVIDER;
    return true;
}

void CelProviderExit(CelSession *s) {
    if (s == NULL) {
        s = CelSessionCurrent();
    }
    _CelSessionExitGroup(s);
}

const void *CelContextLookup(const CelSession *s, CelId typeId, size_t expectedSize) {
    if (s == NULL) {
        s = CelSessionCurrent();
    }
    if (s == NULL || s->currentDepth == 0u || typeId == 0u) {
        return NULL;
    }

    uint32_t idx = s->currentGroupIndex;
    for (;;) {
        const CelSlotGroup *const g = _CelGroupAt(s, idx);
        if ((g->flags & CEL_GROUP_FLAG_PROVIDER) != 0u) {
            const uint32_t gid = (uint32_t)g->userData;
            for (uint32_t i = 0u; i < s->slotCount; ++i) {
                const CelSlotEntry *const slot = &s->slots[i];
                if (slot->groupId == gid && slot->slotOrdinal == CEL_SLOT_ORD_PROVIDER) {
                    const uint8_t *const           raw = &s->dataArena[slot->arenaOffset];
                    const CelProviderRecord *const hdr = (const CelProviderRecord *)(const void *)raw;
                    if (hdr->typeId == typeId && hdr->size == (uint32_t)expectedSize) {
                        return raw + sizeof(CelProviderRecord);
                    }
                }
            }
        }
        if (idx == 0u || g->parentIndex == idx) {
            break;
        }
        idx = g->parentIndex;
    }
    return NULL;
}

/* ============================================================================
 * Declarative cel_has Component Set Reconciliation
 * ============================================================================ */

void _CelSessionBeginGroupComponents(CelSession *s, uint64_t groupId) {
    for (uint32_t i = 0u; i < s->componentCount; ++i) {
        if (s->components[i].groupId == groupId) {
            s->components[i].seenThisPass = false;
        }
    }
}

bool CelSessionDeclareComponent(
    CelSession *session,
    uint64_t    typeKey,
    size_t      size,
    const void *data)
{
    if (session == NULL) {
        session = CelSessionCurrent();
    }
    if (session == NULL || session->currentDepth == 0u || typeKey == 0u) {
        return false;
    }

    CelSlotGroup *const g     = _CelGroupAt(session, session->currentGroupIndex);
    const uint64_t      gid   = g->userData;
    const uint64_t      vHash = CelString.hash64(data, size);

    g->flags |= (uint16_t)CEL_GROUP_FLAG_HAS_COMPONENTS;

    for (uint32_t i = 0u; i < session->componentCount; ++i) {
        CelComponentEntry *const entry = &session->components[i];
        if (entry->groupId == gid && entry->typeKey == typeKey) {
            entry->seenThisPass = true;
            if (entry->valueHash != vHash || entry->size != (uint32_t)size) {
                entry->valueHash = vHash;
                entry->size      = (uint32_t)size;
                return CelSessionStageSet(session, gid, typeKey, size, data);
            }
            return true;
        }
    }

    if (session->componentCount >= session->maxComponents) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.transaction", cel_source_here(),
            "Session cel_has component tracking capacity (%u) exhausted",
            session->maxComponents);
        return false;
    }

    session->components[session->componentCount++] = (CelComponentEntry){
        gid, typeKey, vHash, (uint32_t)size, true, {0}
    };
    return CelSessionStageSet(session, gid, typeKey, size, data);
}

void _CelSessionReconcileGroupComponents(CelSession *s, uint64_t groupId) {
    for (uint32_t i = 0u; i < s->componentCount;) {
        CelComponentEntry *const entry = &s->components[i];
        if (entry->groupId == groupId && !entry->seenThisPass) {
            const uint64_t removedType = entry->typeKey;
            s->componentCount -= 1u;
            memmove(&s->components[i],
                    &s->components[i + 1u],
                    (size_t)(s->componentCount - i) * sizeof(CelComponentEntry));
            (void)CelSessionStageRemove(s, groupId, removedType);
            continue;
        }
        ++i;
    }
}

void _CelSessionPurgeGroupComponents(CelSession *s, uint64_t groupId) {
    bool hadAny = false;
    for (uint32_t i = 0u; i < s->componentCount;) {
        if (s->components[i].groupId == groupId) {
            hadAny = true;
            s->componentCount -= 1u;
            memmove(&s->components[i],
                    &s->components[i + 1u],
                    (size_t)(s->componentCount - i) * sizeof(CelComponentEntry));
            continue;
        }
        ++i;
    }
    if (hadAny) {
        (void)CelSessionStageDelete(s, groupId);
    }
}

/* ============================================================================
 * Session UserData & Post-Step Hook Accessors
 * ============================================================================ */

void *_CelSessionUserData(const CelSession *session) {
    return (session != NULL && session->magic == CEL_SESSION_MAGIC) ? session->userData : NULL;
}

void _CelSessionSetUserData(CelSession *session, void *userData) {
    if (session != NULL && session->magic == CEL_SESSION_MAGIC) {
        session->userData = userData;
    }
}

void _CelSessionSetPostStepHook(CelSession *session, CelPostStepFn hook, void *userData) {
    if (session != NULL && session->magic == CEL_SESSION_MAGIC) {
        session->postStepHook     = hook;
        session->postStepUserData = userData;
    }
}
