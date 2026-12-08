/** @file session_lifecycle.c
 * @brief Thread-local session context, CelProfile sizing, CelMem/slab table carving,
 *        create/drop lifecycle, root attachment, needsStep, and invalidateAll.
 */
#define CELS_NO_KWARGS 1
#include "session_internal.h"
#include "../platform/thread_internal.h"

static CEL_THREAD_LOCAL CelSession *s_tlsCurrentSession = NULL;

CelSession *CelSessionCurrent(void) {
    return s_tlsCurrentSession;
}

void _CelSessionSetCurrent(CelSession *session) {
    s_tlsCurrentSession = session;
}

void *_CelSessionCurrentUserData(void) {
    const CelSession *const s = s_tlsCurrentSession;
    if (s == NULL) {
        return NULL;
    }
    return (s->activeRootUserData != NULL) ? s->activeRootUserData : s->userData;
}

static void _CelSessionAutoDropHook(void *ptr) {
    _CelSessionDrop((CelSession *)ptr);
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((constructor))
static void _CelSessionRegisterAutoHookCtor(void) {
    cel_detail_register_auto_hook(CEL_SESSION_MAGIC, _CelSessionAutoDropHook);
}
#endif

static void _CelSessionEnsureAutoHook(void) {
    static uint32_t s_registered = 0u;
    if (__atomic_load_n(&s_registered, __ATOMIC_ACQUIRE) == 0u) {
        cel_detail_register_auto_hook(CEL_SESSION_MAGIC, _CelSessionAutoDropHook);
        __atomic_store_n(&s_registered, 1u, __ATOMIC_RELEASE);
    }
}

typedef struct CelSessionBudget {
    size_t   totalBytes;
    size_t   minArenaBytes;
    uint32_t maxGroups;
    uint32_t maxSlots;
    uint32_t maxStates;
    uint32_t maxCleanups;
    uint32_t maxComponents;
    uint32_t maxQueue;
    uint32_t maxEvents;
    uint32_t maxListeners;
    uint32_t maxTasks;
    uint32_t txOps;
    uint32_t txDataBytes;
} CelSessionBudget;

static size_t _CelEstimateMetadataBytes(const CelSessionBudget *b) {
    return ((size_t)b->maxGroups * sizeof(CelSlotGroup) * 2u) +
           ((size_t)b->maxSlots * sizeof(CelSlotEntry)) +
           ((size_t)b->maxStates * sizeof(CelStateCell)) +
           ((size_t)b->maxCleanups * sizeof(CelCleanupHook)) +
           ((size_t)b->maxComponents * sizeof(CelComponentEntry)) +
           ((size_t)b->maxQueue * sizeof(uint64_t) * 2u) +
           ((size_t)b->maxEvents * sizeof(CelEventRecord)) +
           ((size_t)b->maxListeners * sizeof(CelEventListener)) +
           ((size_t)b->maxTasks * sizeof(CelTaskEventWaiter)) +
           (2u * (((size_t)b->txOps * sizeof(CelTransactionOp)) + (size_t)b->txDataBytes)) +
           320u; /* Table alignment slack */
}

static CelSessionBudget _CelComputeBudget(CelRuntimeConfig cfg) {
    const size_t fixedCap = (cfg.memory != NULL)
                                ? (cfg.memory->capacity - cfg.memory->offset)
                                : ((cfg.slab != NULL || cfg.slabBytes > 0u) ? cfg.slabBytes : 0u);

    CelProfile eff = cfg.profile;
    if (eff == CEL_PROFILE_CUSTOM && fixedCap == 0u &&
        cfg.maxGroups == 0u && cfg.dataArenaBytes == 0u) {
        eff = CEL_PROFILE_APP_1M;
    }

    CelSessionBudget b;
    switch (eff) {
        case CEL_PROFILE_MICRO_16K:
            b = (CelSessionBudget){ CEL_KB(16), CEL_KB(2), 32u, 48u, 8u, 32u, 16u, 32u, 4u, 8u, 4u, 16u, 512u };
            break;
        case CEL_PROFILE_TUI_256K:
            b = (CelSessionBudget){ CEL_KB(256), CEL_KB(32), 512u, 512u, 128u, 512u, 256u, 256u, 32u, 32u, 32u, 256u, CEL_KB(8) };
            break;
        case CEL_PROFILE_GAME_8M:
            b = (CelSessionBudget){ CEL_MB(8), CEL_MB(2), 8192u, 8192u, 2048u, 8192u, 4096u, 4096u, 256u, 256u, 256u, 4096u, CEL_KB(128) };
            break;
        case CEL_PROFILE_APP_1M:
        default:
            b = (CelSessionBudget){ CEL_MB(1), CEL_KB(128), 2048u, 2048u, 512u, 2048u, 1024u, 1024u, 64u, 64u, 64u, 1024u, CEL_KB(32) };
            break;
    }

    if (cfg.maxGroups > 0u)       { b.maxGroups       = cfg.maxGroups; }
    if (cfg.maxSlots > 0u)        { b.maxSlots        = cfg.maxSlots; }
    else if (cfg.maxGroups > 0u)  { b.maxSlots        = cfg.maxGroups + 4u; }
    if (cfg.maxStates > 0u)       { b.maxStates       = cfg.maxStates; }
    if (cfg.maxCleanups > 0u)     { b.maxCleanups     = cfg.maxCleanups; }
    else if (cfg.maxGroups > 0u)  { b.maxCleanups     = cfg.maxGroups; }
    if (cfg.maxQueue > 0u)        { b.maxQueue        = cfg.maxQueue; }
    if (cfg.maxEvents > 0u)       { b.maxEvents       = cfg.maxEvents; b.maxListeners = cfg.maxEvents; }
    if (cfg.maxTasks > 0u)        { b.maxTasks        = cfg.maxTasks; }
    if (cfg.maxTransactions > 0u) { b.txOps           = cfg.maxTransactions; }
    if (cfg.dataArenaBytes > 0u)  { b.minArenaBytes   = cfg.dataArenaBytes; }

    /* Proportionally scale unpinned metadata tables to fit caller-provided fixed slabs (4 KiB+) */
    if (fixedCap > 0u) {
        b.totalBytes = fixedCap;
        const size_t targetArena = (cfg.dataArenaBytes > 0u)
                                       ? cfg.dataArenaBytes
                                       : ((fixedCap <= CEL_KB(8)) ? 384u : (fixedCap / 5u));
        for (uint32_t pass = 0u; pass < 16u; ++pass) {
            if (_CelEstimateMetadataBytes(&b) + targetArena <= fixedCap) {
                break;
            }
            if (cfg.maxGroups == 0u && b.maxGroups > 8u)         { b.maxGroups /= 2u; }
            if (cfg.maxSlots == 0u && b.maxSlots > b.maxGroups)  { b.maxSlots = (b.maxSlots + b.maxGroups) / 2u; }
            else if (cfg.maxSlots == 0u && cfg.maxGroups == 0u && b.maxSlots > 8u) { b.maxSlots /= 2u; }
            if (cfg.maxStates == 0u && b.maxStates > 2u)         { b.maxStates /= 2u; }
            if (cfg.maxCleanups == 0u && b.maxCleanups > 4u)     { b.maxCleanups /= 2u; }
            if (b.maxComponents > 2u)                            { b.maxComponents /= 2u; }
            if (cfg.maxQueue == 0u && b.maxQueue > 8u)           { b.maxQueue /= 2u; }
            if (cfg.maxEvents == 0u && b.maxEvents > 1u)         { b.maxEvents /= 2u; }
            if (cfg.maxEvents == 0u && b.maxListeners > 2u)      { b.maxListeners /= 2u; }
            if (cfg.maxTasks == 0u && b.maxTasks > 1u)           { b.maxTasks /= 2u; }
            if (cfg.maxTransactions == 0u && b.txOps > 2u)       { b.txOps /= 2u; }
            if (b.txDataBytes > 64u)                             { b.txDataBytes /= 2u; }
        }
    } else {
        const size_t estMeta = _CelEstimateMetadataBytes(&b) + CEL_KB(2);
        if (b.totalBytes < estMeta + b.minArenaBytes) {
            b.totalBytes = estMeta + b.minArenaBytes;
        }
    }
    return b;
}

static void *_CelCarveTable(CelMem *mem, size_t elemSize, uint32_t count, size_t align) {
    const size_t total = elemSize * (size_t)count;
    void *const  ptr   = CelMemory.allocAligned(mem, total, align);
    if (ptr != NULL) {
        memset(ptr, 0, total);
    }
    return ptr;
}

CelResult _CelSessionCreate(CelSession *outSession, CelRuntimeConfig config) {
    if (outSession == NULL) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.session", cel_source_here(),
            "Cel.Session.create requires a non-NULL outSession pointer");
    }
    _CelSessionEnsureAutoHook();

    /* Copy caller memory descriptor if outSession was zeroed/reused */
    if (config.slab != NULL) {
        if (config.slabBytes < CEL_KB(4) || (((uintptr_t)config.slab) % 64u) != 0u) {
            memset(outSession, 0, sizeof(*outSession));
            return CelError.report(
                CEL_ERR_INVALID_ARG, "cels.session", cel_source_here(),
                "Caller session slab must be 64-byte aligned and >= 4 KiB");
        }
    }

    memset(outSession, 0, sizeof(*outSession));
    const CelSessionBudget b = _CelComputeBudget(config);

    if (config.memory != NULL) {
        if (config.memory->magic != CEL_MEM_MAGIC ||
            config.memory->mode == (uint32_t)CEL_MEM_UNINITIALIZED) {
            return CelError.report(
                CEL_ERR_INVALID_ARG, "cels.session", cel_source_here(),
                "config.memory must point to an initialized CelMem");
        }
        outSession->mem     = *config.memory;
        outSession->ownsMem = false;
    } else if (config.slab != NULL) {
        outSession->mem     = CelMemory.fromSlab(config.slab, config.slabBytes);
        outSession->ownsMem = true;
    } else {
        const size_t reserve = (config.slabBytes > 0u) ? config.slabBytes : b.totalBytes;
        outSession->mem     = CelMemory.createWithMax(reserve);
        outSession->ownsMem = true;
    }

    if (outSession->mem.magic != CEL_MEM_MAGIC) {
        return CEL_ERR_OUT_OF_MEMORY;
    }

    CelMem *const m = (config.memory != NULL) ? config.memory : &outSession->mem;

    outSession->groups            = (CelSlotGroup *)_CelCarveTable(m, sizeof(CelSlotGroup), b.maxGroups, 32u);
    outSession->reorderScratch    = (CelSlotGroup *)_CelCarveTable(m, sizeof(CelSlotGroup), b.maxGroups, 32u);
    outSession->slots             = (CelSlotEntry *)_CelCarveTable(m, sizeof(CelSlotEntry), b.maxSlots, 16u);
    outSession->stateCells        = (CelStateCell *)_CelCarveTable(m, sizeof(CelStateCell), b.maxStates, 16u);
    outSession->cleanups          = (CelCleanupHook *)_CelCarveTable(m, sizeof(CelCleanupHook), b.maxCleanups, 16u);
    outSession->components        = (CelComponentEntry *)_CelCarveTable(m, sizeof(CelComponentEntry), b.maxComponents, 16u);
    outSession->invalidationQueue = (uint64_t *)_CelCarveTable(m, sizeof(uint64_t), b.maxQueue, 16u);
    outSession->nextFrameQueue    = (uint64_t *)_CelCarveTable(m, sizeof(uint64_t), b.maxQueue, 16u);

    outSession->eventQueue.records          = (CelEventRecord *)_CelCarveTable(m, sizeof(CelEventRecord), b.maxEvents, 16u);
    outSession->eventQueue.recordCapacity   = b.maxEvents;
    outSession->eventQueue.listeners        = (CelEventListener *)_CelCarveTable(m, sizeof(CelEventListener), b.maxListeners, 16u);
    outSession->eventQueue.listenerCapacity = b.maxListeners;
    outSession->eventQueue.waiters          = (CelTaskEventWaiter *)_CelCarveTable(m, sizeof(CelTaskEventWaiter), b.maxTasks, 16u);
    outSession->eventQueue.waiterCapacity   = b.maxTasks;

    for (uint32_t i = 0u; i < 2u; ++i) {
        outSession->transactionBatches[i].ops          = (CelTransactionOp *)_CelCarveTable(m, sizeof(CelTransactionOp), b.txOps, 16u);
        outSession->transactionBatches[i].opCapacity   = b.txOps;
        outSession->transactionBatches[i].data         = (uint8_t *)_CelCarveTable(m, 1u, b.txDataBytes, 16u);
        outSession->transactionBatches[i].dataCapacity = b.txDataBytes;
    }

    const size_t alignedOff = (m->offset + 63u) & ~(size_t)63u;
    size_t arenaBytes = 0u;
    if (config.dataArenaBytes > 0u) {
        arenaBytes = (config.dataArenaBytes + 63u) & ~(size_t)63u;
    } else if (alignedOff < m->capacity) {
        arenaBytes = (m->capacity - alignedOff) & ~(size_t)63u;
        if (arenaBytes > (size_t)UINT32_MAX - 64u) {
            arenaBytes = (size_t)UINT32_MAX & ~(size_t)63u;
        }
    }

    if (outSession->groups == NULL || outSession->reorderScratch == NULL ||
        outSession->slots == NULL || outSession->stateCells == NULL ||
        outSession->cleanups == NULL || outSession->components == NULL ||
        outSession->invalidationQueue == NULL || outSession->nextFrameQueue == NULL ||
        outSession->eventQueue.records == NULL || outSession->eventQueue.listeners == NULL ||
        outSession->eventQueue.waiters == NULL ||
        outSession->transactionBatches[0].ops == NULL || outSession->transactionBatches[0].data == NULL ||
        outSession->transactionBatches[1].ops == NULL || outSession->transactionBatches[1].data == NULL ||
        arenaBytes < 256u) {
        if (outSession->ownsMem) {
            CelMemory.drop(&outSession->mem);
        }
        memset(outSession, 0, sizeof(*outSession));
        return CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.session", cel_source_here(),
            "Insufficient session slab/arena budget to carve session tables and dataArena");
    }

    outSession->dataArena = (uint8_t *)CelMemory.allocAligned(m, arenaBytes, 64u);
    if (outSession->dataArena == NULL) {
        if (outSession->ownsMem) {
            CelMemory.drop(&outSession->mem);
        }
        memset(outSession, 0, sizeof(*outSession));
        return CEL_ERR_OUT_OF_MEMORY;
    }
    if (config.memory != NULL) {
        outSession->mem = *config.memory;
    }

    outSession->magic              = CEL_SESSION_MAGIC;
    outSession->profile            = (config.profile == CEL_PROFILE_CUSTOM) ? CEL_PROFILE_APP_1M : config.profile;
    outSession->engine             = config.engine;
    outSession->userData           = config.userData;
    outSession->owningThreadToken  = _CelPlatformCurrentThreadToken();
    outSession->dataArenaSize      = arenaBytes;
    outSession->maxGroups          = b.maxGroups;
    outSession->groupsGapStart     = 0u;
    outSession->groupsGapEnd       = b.maxGroups;
    outSession->maxSlots           = b.maxSlots;
    outSession->nextGroupId        = 1u;
    outSession->dataGapStart       = 0u;
    outSession->dataGapEnd         = (uint32_t)arenaBytes;
    outSession->maxStates          = b.maxStates;
    outSession->maxCleanups        = b.maxCleanups;
    outSession->maxComponents      = b.maxComponents;
    outSession->maxQueue           = b.maxQueue;
    outSession->maxDrainIterations = (config.maxDrainIterations > 0u) ? config.maxDrainIterations : 8u;
    if (s_tlsCurrentSession == NULL) {
        s_tlsCurrentSession = outSession;
    }
    return CEL_OK;
}

CelResult _CelSessionCreateDefault(CelSession *outSession) {
    CelRuntimeConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.profile = CEL_PROFILE_APP_1M;
    return _CelSessionCreate(outSession, cfg);
}

void _CelSessionDrop(CelSession *session) {
    if (session == NULL || session->magic != CEL_SESSION_MAGIC) {
        return;
    }
    CelSession *const prev = s_tlsCurrentSession;
    s_tlsCurrentSession = session;

    while (session->maxGroups > 0u && _CelGroupLogicalCount(session) > 0u) {
        _CelPruneSubtree(session, 0u);
    }

    s_tlsCurrentSession = (prev == session) ? NULL : prev;

    if (session->ownsMem) {
        CelMemory.drop(&session->mem);
    }
    memset(session, 0, sizeof(*session));
}

CelResult _CelSessionAttachRootIf(
    CelSession *session,
    CelId       rootKey,
    CelRootFn   rootFn,
    void       *userData,
    CelEvalFn   evalFn,
    void       *evalCtx)
{
    if (session == NULL || session->magic != CEL_SESSION_MAGIC || rootKey == 0u || rootFn == NULL) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.session", cel_source_here(),
            "Cel.Session.attachRoot requires an initialized session, non-zero key, and non-NULL rootFn");
    }

    for (uint32_t i = 0u; i < session->attachedCount; ++i) {
        if (session->attachedRoots[i].key == rootKey) {
            session->attachedRoots[i].rootFn     = rootFn;
            session->attachedRoots[i].userData   = userData;
            session->attachedRoots[i].evalFn     = evalFn;
            session->attachedRoots[i].evalCtx    = evalCtx;
            session->attachedRoots[i].isAttached = true;
            return CEL_OK;
        }
    }

    if (session->attachedCount >= CEL_MAX_ATTACHED_ROOTS) {
        return CelError.report(
            CEL_ERR_CAPACITY, "cels.session", cel_source_here(),
            "Exceeded maximum attached root compositions (%u)", (unsigned)CEL_MAX_ATTACHED_ROOTS);
    }

    session->attachedRoots[session->attachedCount++] = (CelAttachedRoot){
        rootKey, rootFn, userData, evalFn, evalCtx, true, {0}
    };
    return CEL_OK;
}

CelResult _CelSessionAttachRoot(
    CelSession *session,
    CelId       rootKey,
    CelRootFn   rootFn,
    void       *userData)
{
    return _CelSessionAttachRootIf(session, rootKey, rootFn, userData, NULL, NULL);
}

void _CelSessionDetachRoot(CelSession *session, CelId rootKey) {
    if (session == NULL || session->magic != CEL_SESSION_MAGIC || rootKey == 0u) {
        return;
    }
    CelSession *const prev = s_tlsCurrentSession;
    s_tlsCurrentSession = session;
    for (uint32_t i = 0u; i < session->attachedCount; ++i) {
        if (session->attachedRoots[i].key == rootKey) {
            session->attachedRoots[i].isAttached = false;
            session->attachedRoots[i].rootFn     = NULL;
            session->attachedRoots[i].userData   = NULL;
            session->attachedRoots[i].evalFn     = NULL;
            session->attachedRoots[i].evalCtx    = NULL;
            _CelPruneSubtreeByKey(session, rootKey);
            break;
        }
    }
    s_tlsCurrentSession = prev;
}

bool _CelSessionNeedsStep(const CelSession *session) {
    if (session == NULL || session->magic != CEL_SESSION_MAGIC) {
        return false;
    }
    if (!session->hasComposedOnce || session->isFullInvalidationPending) {
        return true;
    }
    if (session->queueCount > 0u || session->nextFrameQueueCount > 0u ||
        session->eventQueue.count > 0u) {
        return true;
    }
    for (uint32_t i = 0u; i < session->stateCellCount; ++i) {
        if (session->stateCells[i].inUse && session->stateCells[i].isDirty) {
            return true;
        }
    }
    return false;
}

void _CelSessionInvalidateAll(CelSession *session) {
    if (session == NULL || session->magic != CEL_SESSION_MAGIC) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.session", cel_source_here(),
            "Cel.Session.invalidateAll requires an initialized CelSession");
        return;
    }
    const uint32_t totalGroups = _CelGroupLogicalCount(session);
    for (uint32_t i = 0u; i < totalGroups; ++i) {
        CelSlotGroup *const g = _CelGroupAt(session, i);
        g->flags |= (uint16_t)CEL_GROUP_FLAG_INVALIDATED;
        if (i > 0u) {
            g->flags |= (uint16_t)CEL_GROUP_FLAG_CONTAINS_INVALIDATED;
        }
        g->flags &= (uint16_t)~CEL_GROUP_FLAG_FRESH_MOUNT;
    }
    session->isFullInvalidationPending = true;
}

void _CelSessionInvalidateKey(CelSession *session, CelId key) {
    if (session == NULL) {
        session = s_tlsCurrentSession;
    }
    if (session == NULL || session->magic != CEL_SESSION_MAGIC || key == 0u) {
        return;
    }
    for (uint32_t i = 0u; i < session->nextFrameQueueCount; ++i) {
        if (session->nextFrameQueue[i] == key) {
            return;
        }
    }
    if (session->nextFrameQueueCount < session->maxQueue) {
        session->nextFrameQueue[session->nextFrameQueueCount++] = key;
    } else {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.session", cel_source_here(),
            "Session next-frame invalidation queue capacity (%u) exhausted", session->maxQueue);
    }
}

void _CelSessionInvalidateKeyImmediate(CelSession *session, CelId key) {
    if (session == NULL) {
        session = s_tlsCurrentSession;
    }
    if (session == NULL || session->magic != CEL_SESSION_MAGIC || key == 0u) {
        return;
    }
    if (session->isRecomposing) {
        for (uint32_t i = 0u; i < session->queueCount; ++i) {
            if (session->invalidationQueue[i] == key) {
                return;
            }
        }
        if (session->queueCount < session->maxQueue) {
            session->invalidationQueue[session->queueCount++] = key;
        } else {
            (void)CelError.report(
                CEL_ERR_CAPACITY, "cels.session", cel_source_here(),
                "Session active invalidation queue capacity (%u) exhausted", session->maxQueue);
        }
        return;
    }
    _CelSessionInvalidateKey(session, key);
}

uint32_t _CelSessionActiveGroupCount(const CelSession *session) {
    if (session == NULL || session->magic != CEL_SESSION_MAGIC) {
        return 0u;
    }
    return _CelGroupLogicalCount(session);
}
