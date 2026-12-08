/** @file engine.h
 * @brief Opaque 64B-aligned CelThread & CelMutex (zero OS headers in include/),
 *        multi-session CelEngine supervisor, and monotonic broadcast ring bus.
 */
#ifndef CELS_ENGINE_H
#define CELS_ENGINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cels/base/platform.h"
#include "cels/base/error.h"
#include "cels/memory/memory.h"
#include "cels/text/slice.h"
#include "cels/session.h"
#include "cels/event.h"

#ifndef CELS_ENABLE_THREADS
    #if defined(CELS_FREESTANDING) && CELS_FREESTANDING
        #define CELS_ENABLE_THREADS 0
    #else
        #define CELS_ENABLE_THREADS 1
    #endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define CEL_ENGINE_MAGIC            0x43454C45u /* 'CELE' at offset 0 for cel_auto */
#define CEL_MUTEX_MAGIC             0x43454D58u /* 'CEMX' at offset 0 for cel_auto */
#define CEL_THREAD_MAGIC            0x43455448u /* 'CETH' at offset 0 for cel_auto */
#define CEL_MAX_SECONDARY_SESSIONS  7u
#define CEL_BROADCAST_RING_CAPACITY 256u

/** Opaque 64B-aligned OS thread handle (zero OS thread header leaks). */
typedef struct CEL_ALIGN64 CelThread {
    CEL_ALIGN64 uint8_t opaque[64];
} CelThread;

/** Opaque 64B-aligned OS mutex handle (zero OS thread header leaks). */
typedef struct CEL_ALIGN64 CelMutex {
    CEL_ALIGN64 uint8_t opaque[64];
} CelMutex;

CEL_STATIC_ASSERT(sizeof(CelThread) == 64u, cel_thread_size_64);
CEL_STATIC_ASSERT(sizeof(CelMutex) == 64u, cel_mutex_size_64);

typedef void (*CelThreadFn)(void *userData);
typedef CelRuntimeConfig CelEngineConfig;

typedef struct CelBroadcastSlot {
    uint64_t       seq;
    CelEventRecord record;
} CelBroadcastSlot;

typedef struct CEL_ALIGN64 CelEngineWorkerEntry {
    CelThread         thread;         /* 64 B */
    CelSession       *session;        /*  8 B: Carved from engine->mem */
    struct CelEngine *engine;         /*  8 B */
    CelRootFn         rootFn;         /*  8 B */
    void             *userData;       /*  8 B */
    uint64_t          nameHash;       /*  8 B */
    char              name[16];       /* 16 B */
    uint32_t          tickIntervalMs; /*  4 B */
    bool              isUsed;         /*  1 B */
    bool              isThreaded;     /*  1 B */
    uint8_t           _pad0[2];       /*  2 B -> 128 B total */
} CelEngineWorkerEntry;

CEL_STATIC_ASSERT(sizeof(CelEngineWorkerEntry) == 128u, cel_engine_worker_size_128);

/** ~3.9 KiB stack-safe multi-session engine control block. */
typedef struct CEL_ALIGN64 CelEngine {
    uint32_t             magic;             /* Offset 0: CEL_ENGINE_MAGIC */
    CelEngineMode        mode;
    uint64_t             broadcastWriteSeq;
    CelBroadcastSlot    *broadcastRing;
    uint32_t             broadcastCapacity;
    uint32_t             workerCount;
    uint32_t             quitRequested;
    uint8_t              _padHeader[28];
    CEL_ALIGN64 CelMem   mem;               /* 64 B: Carves broadcastRing & worker sessions */
    CelMutex             broadcastMutex;    /* 64 B */
    CelSession           mainSession;       /* ~2.8 KiB */
    CelEngineWorkerEntry workers[CEL_MAX_SECONDARY_SESSIONS]; /* 7 * 128 B = 896 B */
} CelEngine;

CEL_STATIC_ASSERT(offsetof(CelEngine, magic) == 0u, cel_engine_magic_offset_0);
CEL_STATIC_ASSERT(sizeof(CelEngine) <= 4096u, cel_engine_stack_safe);

/* Platform Mutex & Thread runtime entrypoints */
CelResult _CelMutexInit(CelMutex *mutex);
void      _CelMutexDestroy(CelMutex *mutex);
void      _CelMutexLock(CelMutex *mutex);
void      _CelMutexUnlock(CelMutex *mutex);

CelResult _CelThreadSpawn(CelThread *outThread, CelThreadFn fn, void *userData);
void      _CelThreadJoin(CelThread *thread);
void      _CelThreadSleepMs(uint32_t ms);
double    _CelThreadMonotonicMs(void);

typedef struct CelMutexApi {
    CelResult (*init)(CelMutex *mutex);
    void      (*destroy)(CelMutex *mutex);
    void      (*lock)(CelMutex *mutex);
    void      (*unlock)(CelMutex *mutex);
} CelMutexApi;

#define CEL_MUTEX_API_INIT { \
    _CelMutexInit, \
    _CelMutexDestroy, \
    _CelMutexLock, \
    _CelMutexUnlock \
}

typedef struct CelThreadApi {
    CelResult (*spawn)(CelThread *outThread, CelThreadFn fn, void *userData);
    void      (*join)(CelThread *thread);
    void      (*sleepMs)(uint32_t ms);
    double    (*monotonicMs)(void);
} CelThreadApi;

#define CEL_THREAD_API_INIT { \
    _CelThreadSpawn, \
    _CelThreadJoin, \
    _CelThreadSleepMs, \
    _CelThreadMonotonicMs \
}

/* CelEngine runtime entrypoints */
CelResult   _CelEngineCreate(CelEngine *outEngine, CelRuntimeConfig config);
CelResult   _CelEngineCreateDefault(CelEngine *outEngine);
void        _CelEngineDrop(CelEngine *engine);
CelSession *_CelEngineMainSession(CelEngine *engine);
CelResult   _CelEngineCreateSession(
    CelEngine   *engine,
    CelStr       name,
    CelProfile   profile,
    CelSession **outSession);
CelResult   _CelEngineSpawnSession(
    CelEngine *engine,
    CelStr     name,
    CelProfile profile,
    CelRootFn  rootFn,
    void      *userData,
    uint32_t   tickIntervalMs);
CelSession *_CelEngineGetSession(CelEngine *engine, CelStr name);
CelResult   _CelEngineSpawnThread(
    CelEngine   *engine,
    CelThread   *outThread,
    CelThreadFn  fn,
    void        *userData);
void        _CelEngineJoinThread(CelThread *thread);
CelResult   _CelEngineBroadcast(
    CelEngine  *engine,
    CelId       typeId,
    const void *payload,
    size_t      size);
void        _CelEngineDrainBroadcasts(CelEngine *engine);
CelResult   _CelEngineStep(CelEngine *engine, float dtMs);
bool        _CelEngineNeedsStep(const CelEngine *engine);
void        _CelEngineSetMode(CelEngine *engine, CelEngineMode mode);
void        _CelEngineRequestQuit(CelEngine *engine);
bool        _CelEngineShouldQuit(const CelEngine *engine);
CelEngine  *_CelEngineCurrent(void);

typedef struct CelEngineApi {
    CelResult   (*create)(CelEngine *outEngine, CelRuntimeConfig config);
    CelResult   (*createDefault)(CelEngine *outEngine);
    void        (*drop)(CelEngine *engine);
    CelSession *(*mainSession)(CelEngine *engine);
    CelResult   (*createSession)(CelEngine *engine, CelStr name, CelProfile profile, CelSession **outSession);
    CelResult   (*spawnSession)(CelEngine *engine, CelStr name, CelProfile profile, CelRootFn rootFn, void *userData, uint32_t tickIntervalMs);
    CelResult   (*spawnWorkerSession)(CelEngine *engine, CelStr name, CelProfile profile, CelRootFn rootFn, void *userData, uint32_t tickIntervalMs);
    CelSession *(*getSession)(CelEngine *engine, CelStr name);
    CelSession *(*findSession)(CelEngine *engine, CelStr name);
    CelResult   (*spawnThread)(CelEngine *engine, CelThread *outThread, CelThreadFn fn, void *userData);
    void        (*joinThread)(CelThread *thread);
    CelResult   (*broadcast)(CelEngine *engine, CelId typeId, const void *payload, size_t size);
    void        (*drainBroadcasts)(CelEngine *engine);
    CelResult   (*step)(CelEngine *engine, float dtMs);
    bool        (*needsStep)(const CelEngine *engine);
    void        (*setMode)(CelEngine *engine, CelEngineMode mode);
    void        (*requestQuit)(CelEngine *engine);
    bool        (*shouldQuit)(const CelEngine *engine);
    CelEngine  *(*current)(void);
} CelEngineApi;

#define CEL_ENGINE_API_INIT { \
    _CelEngineCreate, \
    _CelEngineCreateDefault, \
    _CelEngineDrop, \
    _CelEngineMainSession, \
    _CelEngineCreateSession, \
    _CelEngineSpawnSession, \
    _CelEngineSpawnSession, \
    _CelEngineGetSession, \
    _CelEngineGetSession, \
    _CelEngineSpawnThread, \
    _CelEngineJoinThread, \
    _CelEngineBroadcast, \
    _CelEngineDrainBroadcasts, \
    _CelEngineStep, \
    _CelEngineNeedsStep, \
    _CelEngineSetMode, \
    _CelEngineRequestQuit, \
    _CelEngineShouldQuit, \
    _CelEngineCurrent \
}

#ifdef __cplusplus
}
#endif

#endif /* CELS_ENGINE_H */
