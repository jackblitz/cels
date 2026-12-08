/** @file session.h
 * @brief Stack-safe ~2.8 KiB CelSession control block, CelProfile capacity tiers,
 *        unified CelRuntimeConfig, and CelSessionApi (Cel.Session.*).
 */
#ifndef CELS_SESSION_H
#define CELS_SESSION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cels/base/platform.h"
#include "cels/base/error.h"
#include "cels/memory/memory.h"
#include "cels/text/slice.h"
#include "cels/text/format.h"
#include "cels/data/schema.h"
#include "cels/event.h"
#include "cels/transaction.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CEL_SESSION_MAGIC      0x43454C53u /* 'CELS' at offset 0 for cel_auto */
#define CEL_MAX_DEPTH          64u
#define CEL_MAX_ATTACHED_ROOTS 16u

typedef uint64_t CelId;

CEL_INLINE uint64_t CelKeyIndex(uint64_t baseKey, uint64_t index) {
    return baseKey ^ (index * 0x517CC1B727220A95ULL);
}

typedef enum CelProfile {
    CEL_PROFILE_CUSTOM    = 0,
    CEL_PROFILE_MICRO_16K = 1,
    CEL_PROFILE_TUI_256K  = 2,
    CEL_PROFILE_APP_1M    = 3,
    CEL_PROFILE_GAME_8M   = 4,
    CEL_PROFILE_DEFAULT   = CEL_PROFILE_CUSTOM
} CelProfile;

typedef CelProfile CelSessionProfile;

#ifndef CEL_ENGINE_MODE_DEFINED
#define CEL_ENGINE_MODE_DEFINED
typedef enum CelEngineMode {
    CEL_ENGINE_IMMEDIATE = 0,
    CEL_ENGINE_RETAINED  = 1
} CelEngineMode;
#endif

struct CelEngine;
struct CelSession;
struct CelSlotGroup;
struct CelSlotEntry;
struct CelCleanupHook;
struct CelStateCell;
struct CelComponentEntry;

/* Forward declarations for state introspection & migration callbacks */
#ifndef CEL_STATE_CALLBACK_TYPES_DEFINED
#define CEL_STATE_CALLBACK_TYPES_DEFINED
typedef struct CelStateView           CelStateView;
typedef struct CelStateMigrateContext CelStateMigrateContext;
typedef bool (*CelStateVisitFn)(const CelStateView *view, void *userData);
typedef bool (*CelStateMigrateFn)(const CelStateMigrateContext *ctx, void *userData);
#endif

typedef void (*CelRootFn)(void *userData);
typedef bool (*CelEvalFn)(void *evalCtx);
typedef void (*CelPostStepFn)(struct CelSession *session, void *userData);

/** Unified configuration for both Cel.Session.create and Cel.Engine.create. */
typedef struct CelRuntimeConfig {
    CelProfile         profile;
    CelEngineMode      mode;
    CelMem            *memory;
    void              *slab;
    size_t             slabBytes;
    size_t             dataArenaBytes;
    void              *userData;
    struct CelEngine  *engine;
    uint32_t           workerCount;
    uint32_t           maxGroups;
    uint32_t           maxSlots;
    uint32_t           maxStates;
    uint32_t           maxCleanups;
    uint32_t           maxQueue;
    uint32_t           maxEvents;
    uint32_t           maxTasks;
    uint32_t           maxTransactions;
    uint32_t           maxDrainIterations;
    uint32_t           broadcastCapacity;
} CelRuntimeConfig;

typedef CelRuntimeConfig CelSessionConfig;
typedef CelRuntimeConfig CelSessionCreateArgs;

typedef struct CelAttachedRoot {
    CelId     key;
    CelRootFn rootFn;
    void     *userData;
    CelEvalFn evalFn;
    void     *evalCtx;
    bool      isAttached;
    uint8_t   _pad0[7];
} CelAttachedRoot;

/** ~2.8 KiB stack-safe reactive session control block (all tables carved from mem). */
typedef struct CEL_ALIGN64 CelSession {
    uint32_t          magic;          /* Offset 0: CEL_SESSION_MAGIC (0 when dropped) */
    CelProfile        profile;
    CelId             id;
    bool              ownsMem;
    uint8_t           _padHeader[47]; /* Aligns embedded CelMem to offset 64          */
    CEL_ALIGN64 CelMem mem;           /* 64 B: Virtual CelMem or caller static slab   */

    /* Arena-carved variable-capacity tables (zero inline megabyte arrays!) */
    struct CelSlotGroup      *groups;
    struct CelSlotGroup      *reorderScratch;
    struct CelSlotEntry      *slots;
    uint8_t                  *dataArena;
    struct CelStateCell      *stateCells;
    struct CelCleanupHook    *cleanups;
    struct CelComponentEntry *components;
    uint64_t                 *invalidationQueue;
    uint64_t                 *nextFrameQueue;
    CelTransactionBatch       transactionBatches[2];
    CelEventQueue             eventQueue;

    /* Host supervision, ambient context & state migration hooks */
    struct CelEngine *engine;
    void             *userData;
    void             *activeRootUserData;
    CelPostStepFn     postStepHook;
    void             *postStepUserData;
    CelStateMigrateFn migrateHook;
    void             *migrateUserData;

    /* Deterministic virtual clock & broadcast cursor */
    double   elapsedClockMs;
    uint64_t lastBroadcastSeq;
    float    currentDtMs;
    uint32_t owningThreadToken;

    /* Table capacities, gap-buffer cursors & per-session lookup hints */
    size_t   dataArenaSize;
    uint32_t maxGroups;
    uint32_t groupsGapStart;
    uint32_t groupsGapEnd;
    uint32_t maxSlots;
    uint32_t slotCount;
    uint32_t slotSearchHint;
    uint32_t nextGroupId;
    uint32_t dataGapStart;
    uint32_t dataGapEnd;
    uint32_t maxStates;
    uint32_t stateCellCount;
    uint32_t maxCleanups;
    uint32_t cleanupCount;
    uint32_t maxComponents;
    uint32_t componentCount;
    uint32_t maxQueue;
    uint32_t queueCount;
    uint32_t nextFrameQueueCount;
    uint32_t maxDrainIterations;
    uint32_t attachedCount;
    uint32_t activeBatchIndex;

    /* Active traversal cursor & mutation-guard depths */
    uint32_t currentDepth;
    uint32_t currentGroupIndex;
    uint32_t logicalCursor;
    uint32_t eventHandlerDepth;
    uint32_t lifecycleHookDepth;
    uint16_t currentStateOrdinal;
    uint16_t currentSlotOrdinal;
    uint16_t currentCleanupOrdinal;
    uint16_t _padOrd;

    bool hasComposedOnce;
    bool isRecomposing;
    bool isExecutingTask;
    bool isFullInvalidationPending;
    uint32_t stepEpoch;

    /* Fixed 64-deep traversal stacks */
    uint64_t        pathKeyStack[CEL_MAX_DEPTH];
    uint32_t        groupIndexStack[CEL_MAX_DEPTH];
    uint32_t        oldGroupSizeStack[CEL_MAX_DEPTH];
    uint16_t        stateOrdinalStack[CEL_MAX_DEPTH];
    uint16_t        slotOrdinalStack[CEL_MAX_DEPTH];
    uint16_t        cleanupOrdinalStack[CEL_MAX_DEPTH];
    uint16_t        siblingOrdinalStack[CEL_MAX_DEPTH];
    uint8_t         activeStack[CEL_MAX_DEPTH];
    CelAttachedRoot attachedRoots[CEL_MAX_ATTACHED_ROOTS];
} CelSession;

CEL_STATIC_ASSERT(offsetof(CelSession, magic) == 0u, cel_session_magic_offset_0);
CEL_STATIC_ASSERT(sizeof(CelSession) <= 4096u, cel_session_stack_safe);

/* Runtime entrypoints backing Cel.Session and DSL macros */
CelResult   _CelSessionCreate(CelSession *outSession, CelRuntimeConfig config);
CelResult   _CelSessionCreateDefault(CelSession *outSession);
void        _CelSessionDrop(CelSession *session);
CelResult   _CelSessionAttachRoot(CelSession *session, CelId rootKey, CelRootFn rootFn, void *userData);
CelResult   _CelSessionAttachRootIf(CelSession *session, CelId rootKey, CelRootFn rootFn, void *userData, CelEvalFn evalFn, void *evalCtx);
void        _CelSessionDetachRoot(CelSession *session, CelId rootKey);
CelResult   _CelSessionStep(CelSession *session, float dtMs);
bool        _CelSessionNeedsStep(const CelSession *session);
void        _CelSessionInvalidateAll(CelSession *session);
void        _CelSessionInvalidateKey(CelSession *session, CelId key);
uint32_t    _CelSessionActiveGroupCount(const CelSession *session);
uint32_t    _CelSessionVisitStates(const CelSession *session, CelStateVisitFn visitor, void *userData);
CelResult   _CelSessionHydrateState(CelSession *session, uint64_t pathKey, uint64_t typeId, CelBytes payload);
void        _CelSessionSetMigrateHook(CelSession *session, CelStateMigrateFn hook, void *userData);
uint32_t    _CelSessionCommitTransactions(CelSession *session, CelTransactionHandler handler, void *userData);
void        _CelSessionSwapTransactionBatches(CelSession *session);
const CelTransactionBatch *_CelSessionReadyBatch(const CelSession *session);
void        _CelSessionClearReadyBatch(CelSession *session);
CelSession *CelSessionCurrent(void);
void       *_CelSessionCurrentUserData(void);
void       *_CelSessionUserData(const CelSession *session);
void        _CelSessionSetUserData(CelSession *session, void *userData);
void        _CelSessionSetPostStepHook(CelSession *session, CelPostStepFn hook, void *userData);

/* Tree & slot helpers invoked by Zone-1 / Zone-3 macros */
bool  _CelSessionEnterComposition(CelSession *s, CelId rootKey);
bool  _CelSessionEnterGroup(CelSession *s, CelId key, const void *argBytes, size_t argSize, void **outArgSlot);
bool  _CelSessionEnterKeyScope(CelSession *s, CelId key);
void  _CelSessionExitGroup(CelSession *s);
bool  _CelSessionIsGroupActive(const CelSession *s);
bool  _CelSessionIsFreshMount(const CelSession *s);
CelId _CelSessionCurrentGroupId(const CelSession *s);
void *_CelSessionResolveSlot(
    CelSession            *s,
    uint64_t               typeId,
    size_t                 size,
    const void            *initVal,
    const CelStructSchema *schema,
    void                 (*detachFn)(void *slotPtr, CelSession *session));

#define cel_user_data(Type) ((Type *)_CelSessionCurrentUserData())

typedef struct CelSessionApi {
    CelResult   (*create)(CelSession *outSession, CelRuntimeConfig config);
    CelResult   (*createDefault)(CelSession *outSession);
    void        (*drop)(CelSession *session);
    CelResult   (*attachRoot)(CelSession *session, CelId rootKey, CelRootFn rootFn, void *userData);
    CelResult   (*attachRootIf)(CelSession *session, CelId rootKey, CelRootFn rootFn, void *userData, CelEvalFn evalFn, void *evalCtx);
    void        (*detachRoot)(CelSession *session, CelId rootKey);
    CelResult   (*step)(CelSession *session, float dtMs);
    bool        (*needsStep)(const CelSession *session);
    void        (*invalidateAll)(CelSession *session);
    void        (*invalidateKey)(CelSession *session, CelId key);
    uint32_t    (*activeGroupCount)(const CelSession *session);
    uint32_t    (*visitStates)(const CelSession *session, CelStateVisitFn visitor, void *userData);
    CelResult   (*hydrateState)(CelSession *session, uint64_t pathKey, uint64_t typeId, CelBytes payload);
    void        (*setMigrateHook)(CelSession *session, CelStateMigrateFn hook, void *userData);
    uint32_t    (*commitTransactions)(CelSession *session, CelTransactionHandler handler, void *userData);
    void        (*swapTransactionBatches)(CelSession *session);
    const CelTransactionBatch *(*readyBatch)(const CelSession *session);
    const CelTransactionBatch *(*readTransactions)(const CelSession *session);
    void        (*clearReadyBatch)(CelSession *session);
    CelSession *(*current)(void);
    void       *(*userData)(const CelSession *session);
    void        (*setUserData)(CelSession *session, void *userData);
    void        (*setPostStepHook)(CelSession *session, CelPostStepFn hook, void *userData);
} CelSessionApi;

#define CEL_SESSION_API_INIT { \
    _CelSessionCreate, \
    _CelSessionCreateDefault, \
    _CelSessionDrop, \
    _CelSessionAttachRoot, \
    _CelSessionAttachRootIf, \
    _CelSessionDetachRoot, \
    _CelSessionStep, \
    _CelSessionNeedsStep, \
    _CelSessionInvalidateAll, \
    _CelSessionInvalidateKey, \
    _CelSessionActiveGroupCount, \
    _CelSessionVisitStates, \
    _CelSessionHydrateState, \
    _CelSessionSetMigrateHook, \
    _CelSessionCommitTransactions, \
    _CelSessionSwapTransactionBatches, \
    _CelSessionReadyBatch, \
    _CelSessionReadyBatch, \
    _CelSessionClearReadyBatch, \
    CelSessionCurrent, \
    _CelSessionUserData, \
    _CelSessionSetUserData, \
    _CelSessionSetPostStepHook \
}

#ifdef __cplusplus
}
#endif

#endif /* CELS_SESSION_H */
