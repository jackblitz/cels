/** @file engine.c
 * @brief Multi-session CelEngine supervisor lifecycle, named secondary sessions,
 *        background actor worker thread loops, and deterministic engine stepping.
 */
#define CELS_NO_KWARGS 1
#include "../session/session_internal.h"
#include "../platform/thread_internal.h"

static CEL_THREAD_LOCAL CelEngine *s_tlsCurrentEngine = NULL;

void _CelEngineBindCurrentThread(CelEngine *engine) {
    s_tlsCurrentEngine = engine;
}

CelEngine *_CelEngineCurrent(void) {
    return s_tlsCurrentEngine;
}

static void _CelEngineAutoDropHook(void *ptr) {
    _CelEngineDrop((CelEngine *)ptr);
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((constructor))
static void _CelEngineRegisterAutoHookCtor(void) {
    cel_detail_register_auto_hook(CEL_ENGINE_MAGIC, _CelEngineAutoDropHook);
}
#endif

static void _CelEngineEnsureAutoHook(void) {
    static uint32_t s_registered = 0u;
    if (__atomic_load_n(&s_registered, __ATOMIC_ACQUIRE) == 0u) {
        cel_detail_register_auto_hook(CEL_ENGINE_MAGIC, _CelEngineAutoDropHook);
        __atomic_store_n(&s_registered, 1u, __ATOMIC_RELEASE);
    }
}

static void _CelCopyWorkerName(char dst[16], CelStr name) {
    memset(dst, 0, 16u);
    if (name.data != NULL && name.length > 0u) {
        const size_t copyLen = (name.length < 15u) ? name.length : 15u;
        memcpy(dst, name.data, copyLen);
    }
}

CelResult _CelEngineCreate(CelEngine *outEngine, CelRuntimeConfig config) {
    if (outEngine == NULL) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.engine", cel_source_here(),
            "Cel.Engine.create requires a non-NULL outEngine pointer");
    }
    _CelEngineEnsureAutoHook();
    memset(outEngine, 0, sizeof(*outEngine));

    CelRuntimeConfig mainCfg = config;
    uint32_t         ringCap = (config.broadcastCapacity > 0u)
                                   ? config.broadcastCapacity
                                   : CEL_BROADCAST_RING_CAPACITY;

    if (config.slab != NULL) {
        if (config.slabBytes < CEL_KB(8) || (((uintptr_t)config.slab) % 64u) != 0u) {
            return CelError.report(
                CEL_ERR_INVALID_ARG, "cels.engine", cel_source_here(),
                "Caller engine slab must be 64-byte aligned and >= 8 KiB");
        }
        if (config.broadcastCapacity == 0u && config.slabBytes <= CEL_KB(64)) {
            ringCap = 16u;
        }
        outEngine->mem = CelMemory.fromSlab(config.slab, config.slabBytes);
    } else {
        const size_t engineReserve =
            ((size_t)ringCap * sizeof(CelBroadcastSlot)) +
            ((size_t)CEL_MAX_SECONDARY_SESSIONS * sizeof(CelSession)) +
            CEL_KB(32);
        outEngine->mem = CelMemory.createWithMax(engineReserve);
    }

    if (outEngine->mem.magic != CEL_MEM_MAGIC) {
        memset(outEngine, 0, sizeof(*outEngine));
        return CEL_ERR_OUT_OF_MEMORY;
    }

    outEngine->broadcastRing = (CelBroadcastSlot *)CelMemory.allocAligned(
        &outEngine->mem, (size_t)ringCap * sizeof(CelBroadcastSlot), 64u);
    if (outEngine->broadcastRing == NULL) {
        CelMemory.drop(&outEngine->mem);
        memset(outEngine, 0, sizeof(*outEngine));
        return CEL_ERR_OUT_OF_MEMORY;
    }
    memset(outEngine->broadcastRing, 0, (size_t)ringCap * sizeof(CelBroadcastSlot));
    outEngine->broadcastCapacity = ringCap;

    const CelResult mtxRes = _CelMutexInit(&outEngine->broadcastMutex);
    if (mtxRes != CEL_OK) {
        CelMemory.drop(&outEngine->mem);
        memset(outEngine, 0, sizeof(*outEngine));
        return mtxRes;
    }

    if (config.slab != NULL) {
        const size_t alignedOff = (outEngine->mem.offset + 63u) & ~(size_t)63u;
        if (alignedOff >= outEngine->mem.capacity ||
            (outEngine->mem.capacity - alignedOff) < CEL_KB(4)) {
            _CelMutexDestroy(&outEngine->broadcastMutex);
            CelMemory.drop(&outEngine->mem);
            memset(outEngine, 0, sizeof(*outEngine));
            return CelError.report(
                CEL_ERR_OUT_OF_MEMORY, "cels.engine", cel_source_here(),
                "Engine slab too small to partition broadcastRing and mainSession");
        }
        mainCfg.slab      = outEngine->mem.base + alignedOff;
        mainCfg.slabBytes = outEngine->mem.capacity - alignedOff;
    }

    mainCfg.engine = outEngine;
    const CelResult sessRes = _CelSessionCreate(&outEngine->mainSession, mainCfg);
    if (sessRes != CEL_OK) {
        _CelMutexDestroy(&outEngine->broadcastMutex);
        CelMemory.drop(&outEngine->mem);
        memset(outEngine, 0, sizeof(*outEngine));
        return sessRes;
    }

    outEngine->magic             = CEL_ENGINE_MAGIC;
    outEngine->mode              = config.mode;
    outEngine->broadcastWriteSeq = 0u;
    outEngine->quitRequested     = 0u;
    s_tlsCurrentEngine           = outEngine;
    return CEL_OK;
}

CelResult _CelEngineCreateDefault(CelEngine *outEngine) {
    CelRuntimeConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.profile = CEL_PROFILE_APP_1M;
    return _CelEngineCreate(outEngine, cfg);
}

void _CelEngineDrop(CelEngine *engine) {
    if (engine == NULL || engine->magic != CEL_ENGINE_MAGIC) {
        return;
    }

    __atomic_store_n(&engine->quitRequested, 1u, __ATOMIC_RELEASE);

    /* 1. Join all background actor threads before dropping their sessions */
    for (uint32_t i = 0u; i < CEL_MAX_SECONDARY_SESSIONS; ++i) {
        CelEngineWorkerEntry *const w = &engine->workers[i];
        if (w->isUsed && w->isThreaded) {
            _CelThreadJoin(&w->thread);
        }
    }

    /* 2. Drop all secondary sessions in reverse registration order */
    for (uint32_t i = CEL_MAX_SECONDARY_SESSIONS; i > 0u; --i) {
        CelEngineWorkerEntry *const w = &engine->workers[i - 1u];
        if (w->isUsed && w->session != NULL) {
            _CelSessionDrop(w->session);
            w->session = NULL;
            w->isUsed  = false;
        }
    }

    /* 3. Drop primary session, mutex, and engine arena */
    _CelSessionDrop(&engine->mainSession);
    _CelMutexDestroy(&engine->broadcastMutex);
    CelMemory.drop(&engine->mem);

    if (s_tlsCurrentEngine == engine) {
        s_tlsCurrentEngine = NULL;
    }
    memset(engine, 0, sizeof(*engine));
}

CelSession *_CelEngineMainSession(CelEngine *engine) {
    if (engine == NULL || engine->magic != CEL_ENGINE_MAGIC) {
        return NULL;
    }
    return &engine->mainSession;
}

static CelEngineWorkerEntry *_CelFindWorkerByName(CelEngine *engine, CelStr name, uint64_t nameHash) {
    for (uint32_t i = 0u; i < CEL_MAX_SECONDARY_SESSIONS; ++i) {
        CelEngineWorkerEntry *const w = &engine->workers[i];
        if (w->isUsed && w->nameHash == nameHash) {
            if (name.length >= 16u || strncmp(w->name, name.data, name.length) == 0) {
                return w;
            }
        }
    }
    return NULL;
}

CelSession *_CelEngineGetSession(CelEngine *engine, CelStr name) {
    if (engine == NULL || engine->magic != CEL_ENGINE_MAGIC) {
        return NULL;
    }
    if (name.data == NULL || name.length == 0u ||
        CelString.equals(name, CelStr("main")) ||
        CelString.equals(name, CelStr("root"))) {
        return &engine->mainSession;
    }
    const uint64_t              nameHash = CelString.hash64(name.data, name.length);
    CelEngineWorkerEntry *const found    = _CelFindWorkerByName(engine, name, nameHash);
    return (found != NULL) ? found->session : NULL;
}

static CelResult _CelAllocateSecondarySlot(
    CelEngine             *engine,
    CelStr                 name,
    CelProfile             profile,
    void                  *userData,
    CelEngineWorkerEntry **outEntry)
{
    const uint64_t nameHash = CelString.hash64(name.data, name.length);
    if (_CelFindWorkerByName(engine, name, nameHash) != NULL) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.engine", cel_source_here(),
            "Secondary session with requested name already exists");
    }

    CelEngineWorkerEntry *slot = NULL;
    for (uint32_t i = 0u; i < CEL_MAX_SECONDARY_SESSIONS; ++i) {
        if (!engine->workers[i].isUsed) {
            slot = &engine->workers[i];
            break;
        }
    }
    if (slot == NULL) {
        return CelError.report(
            CEL_ERR_CAPACITY, "cels.engine", cel_source_here(),
            "Maximum secondary session capacity (%u) reached",
            (unsigned)CEL_MAX_SECONDARY_SESSIONS);
    }

    CelSession *const sessMem = (CelSession *)CelMemory.allocAligned(
        &engine->mem, sizeof(CelSession), 64u);
    if (sessMem == NULL) {
        return CEL_ERR_OUT_OF_MEMORY;
    }

    CelRuntimeConfig wCfg;
    memset(&wCfg, 0, sizeof(wCfg));
    wCfg.profile  = (profile == CEL_PROFILE_CUSTOM) ? CEL_PROFILE_TUI_256K : profile;
    wCfg.engine   = engine;
    wCfg.userData = userData;

    CelSession *const prevTls = CelSessionCurrent();
    const CelResult   res     = _CelSessionCreate(sessMem, wCfg);
    _CelSessionSetCurrent(prevTls);
    if (res != CEL_OK) {
        return res;
    }

    _CelMutexLock(&engine->broadcastMutex);
    sessMem->lastBroadcastSeq = engine->broadcastWriteSeq;
    _CelMutexUnlock(&engine->broadcastMutex);

    memset(slot, 0, sizeof(*slot));
    slot->session  = sessMem;
    slot->engine   = engine;
    slot->userData = userData;
    slot->nameHash = nameHash;
    slot->isUsed   = true;
    _CelCopyWorkerName(slot->name, name);
    engine->workerCount += 1u;

    *outEntry = slot;
    return CEL_OK;
}

CelResult _CelEngineCreateSession(
    CelEngine   *engine,
    CelStr       name,
    CelProfile   profile,
    CelSession **outSession)
{
    if (outSession != NULL) {
        *outSession = NULL;
    }
    if (engine == NULL || engine->magic != CEL_ENGINE_MAGIC ||
        name.data == NULL || name.length == 0u || outSession == NULL) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.engine", cel_source_here(),
            "Cel.Engine.createSession requires valid engine, non-empty name, and outSession");
    }

    CelSession *const existing = _CelEngineGetSession(engine, name);
    if (existing != NULL) {
        *outSession = existing;
        return CEL_OK;
    }

    CelEngineWorkerEntry *entry = NULL;
    const CelResult res = _CelAllocateSecondarySlot(engine, name, profile, NULL, &entry);
    if (res != CEL_OK) {
        return res;
    }
    entry->isThreaded = false;
    *outSession       = entry->session;
    return CEL_OK;
}

#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
static void _CelEngineWorkerLoop(void *arg) {
    CelEngineWorkerEntry *const w = (CelEngineWorkerEntry *)arg;
    if (w == NULL || w->session == NULL || w->engine == NULL) {
        return;
    }
    w->session->owningThreadToken = _CelPlatformCurrentThreadToken();
    _CelSessionSetCurrent(w->session);

    const uint32_t sleepMs = (w->tickIntervalMs > 0u) ? w->tickIntervalMs : 16u;
    const float    dtMs    = (float)sleepMs;

    while (!_CelEngineShouldQuit(w->engine)) {
        (void)_CelSessionStep(w->session, dtMs);
        if (_CelEngineShouldQuit(w->engine)) {
            break;
        }
        _CelThreadSleepMs(sleepMs);
    }
    _CelSessionSetCurrent(NULL);
}
#endif

CelResult _CelEngineSpawnSession(
    CelEngine *engine,
    CelStr     name,
    CelProfile profile,
    CelRootFn  rootFn,
    void      *userData,
    uint32_t   tickIntervalMs)
{
    if (engine == NULL || engine->magic != CEL_ENGINE_MAGIC ||
        name.data == NULL || name.length == 0u || rootFn == NULL) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.engine", cel_source_here(),
            "Cel.Engine.spawnSession requires valid engine, non-empty name, and rootFn");
    }

#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    CelEngineWorkerEntry *entry = NULL;
    CelResult res = _CelAllocateSecondarySlot(engine, name, profile, userData, &entry);
    if (res != CEL_OK) {
        return res;
    }

    res = _CelSessionAttachRoot(entry->session, entry->nameHash, rootFn, userData);
    if (res != CEL_OK) {
        _CelSessionDrop(entry->session);
        entry->session       = NULL;
        entry->isUsed        = false;
        engine->workerCount -= 1u;
        return res;
    }

    entry->rootFn         = rootFn;
    entry->tickIntervalMs = (tickIntervalMs > 0u) ? tickIntervalMs : 16u;
    entry->isThreaded     = true;

    res = _CelPlatformThreadSpawnForEngine(engine, &entry->thread, _CelEngineWorkerLoop, entry);
    if (res != CEL_OK) {
        _CelSessionDrop(entry->session);
        entry->session       = NULL;
        entry->isUsed        = false;
        engine->workerCount -= 1u;
        return res;
    }
    return CEL_OK;
#else
    (void)profile;
    (void)userData;
    (void)tickIntervalMs;
    return CelError.report(
        CEL_ERR_UNSUPPORTED, "cels.engine", cel_source_here(),
        "Cel.Engine.spawnSession requires CELS_ENABLE_THREADS=1");
#endif
}

CelResult _CelEngineSpawnThread(
    CelEngine  *engine,
    CelThread  *outThread,
    CelThreadFn fn,
    void       *userData)
{
    if (engine == NULL || engine->magic != CEL_ENGINE_MAGIC) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.engine", cel_source_here(),
            "Cel.Engine.spawnThread requires an initialized CelEngine");
    }
    return _CelPlatformThreadSpawnForEngine(engine, outThread, fn, userData);
}

void _CelEngineJoinThread(CelThread *thread) {
    _CelThreadJoin(thread);
}

CelResult _CelEngineStep(CelEngine *engine, float dtMs) {
    if (engine == NULL || engine->magic != CEL_ENGINE_MAGIC) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.engine", cel_source_here(),
            "Cel.Engine.step requires an initialized CelEngine");
    }

    _CelEngineDrainBroadcasts(engine);

    if (engine->mainSession.attachedCount > 0u) {
        const CelResult mainRes = _CelSessionStep(&engine->mainSession, dtMs);
        if (mainRes != CEL_OK) {
            return mainRes;
        }
    }

    for (uint32_t i = 0u; i < CEL_MAX_SECONDARY_SESSIONS; ++i) {
        CelEngineWorkerEntry *const w = &engine->workers[i];
        if (w->isUsed && !w->isThreaded && w->session != NULL && w->session->attachedCount > 0u) {
            const CelResult secRes = _CelSessionStep(w->session, dtMs);
            if (secRes != CEL_OK) {
                return secRes;
            }
        }
    }
    return CEL_OK;
}

bool _CelEngineNeedsStep(const CelEngine *engine) {
    if (engine == NULL || engine->magic != CEL_ENGINE_MAGIC) {
        return false;
    }

    _CelMutexLock((CelMutex *)(uintptr_t)&engine->broadcastMutex);
    const uint64_t headSeq = engine->broadcastWriteSeq;
    _CelMutexUnlock((CelMutex *)(uintptr_t)&engine->broadcastMutex);

    if (engine->mainSession.attachedCount > 0u &&
        (engine->mainSession.lastBroadcastSeq < headSeq ||
         _CelSessionNeedsStep(&engine->mainSession))) {
        return true;
    }

    for (uint32_t i = 0u; i < CEL_MAX_SECONDARY_SESSIONS; ++i) {
        const CelEngineWorkerEntry *const w = &engine->workers[i];
        if (w->isUsed && !w->isThreaded && w->session != NULL && w->session->attachedCount > 0u) {
            if (w->session->lastBroadcastSeq < headSeq || _CelSessionNeedsStep(w->session)) {
                return true;
            }
        }
    }
    return false;
}

void _CelEngineSetMode(CelEngine *engine, CelEngineMode mode) {
    if (engine != NULL && engine->magic == CEL_ENGINE_MAGIC) {
        engine->mode = mode;
    }
}

void _CelEngineRequestQuit(CelEngine *engine) {
    if (engine == NULL) {
        engine = s_tlsCurrentEngine;
    }
    if (engine != NULL && engine->magic == CEL_ENGINE_MAGIC) {
        __atomic_store_n(&engine->quitRequested, 1u, __ATOMIC_RELEASE);
    }
}

bool _CelEngineShouldQuit(const CelEngine *engine) {
    if (engine == NULL) {
        engine = s_tlsCurrentEngine;
    }
    if (engine == NULL || engine->magic != CEL_ENGINE_MAGIC) {
        return true;
    }
    return __atomic_load_n(&engine->quitRequested, __ATOMIC_ACQUIRE) != 0u;
}
