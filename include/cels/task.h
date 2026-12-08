/** @file task.h
 * @brief Stackful cooperative CelTask coroutines (0..4 typed parameters),
 *        deterministic dtMs cel_wait / cel_yield / cel_await, and automatic
 *        unmount cel_cancel cleanup.
 */
#ifndef CELS_TASK_H
#define CELS_TASK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cels/base/platform.h"
#include "cels/text/format.h"
#include "cels/session.h"

#ifndef CELS_ENABLE_TASKS
    #if defined(CELS_FREESTANDING) && CELS_FREESTANDING
        #define CELS_ENABLE_TASKS 0
    #else
        #define CELS_ENABLE_TASKS 1
    #endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

#ifndef CEL_TYPE_ID
    #define CEL_TYPE_ID(Type) CEL_ID(#Type)
#endif

/** Opaque stackful coroutine context handle (implemented privately in src/platform/). */
typedef struct CelFiber CelFiber;
typedef void (*CelFiberEntryFn)(void *param);
typedef void (*CelTaskCancelFn)(void *boxPtr);

typedef enum CelTaskPhase {
    CEL_TASK_PHASE_RUN    = 1u,
    CEL_TASK_PHASE_CANCEL = 2u
} CelTaskPhase;

typedef struct CelTaskStatus {
    bool isRunning;
    bool isDone;
    bool isCancelled;
} CelTaskStatus;

typedef struct CelTaskState {
    double          wakeAtMs;
    CelFiber       *taskFiber;
    CelFiber       *callerFiber;
    CelTaskCancelFn cancelFn;
    void           *boxPtr;
    uint64_t        groupId;
    uint32_t        lastYieldEpoch;
    bool            isInitialized;
    bool            isRunning;
    bool            isWaitingTimer;
    bool            isYieldedOnce;
    bool            isDone;
    bool            isCancelled;
    bool            cancelHookRan;
    uint8_t         _pad0;
} CelTaskState;

bool          _CelSessionEnterTaskGroup(CelSession *session, CelId key);
CelTaskStatus _CelTaskEnterAndStep(
    CelSession     *session,
    CelTaskState   *state,
    CelFiberEntryFn fiberFn,
    void           *boxPtr);
void _CelTaskSlotCleanup(void *slotPtr, CelSession *session);
void _CelTaskFinishCurrent(void);

void CelTaskYieldCurrent(uint32_t delayMs, bool isTimedWait);
void CelTaskAbortCurrent(void);
bool CelTaskAwaitCurrent(
    uint64_t typeId,
    void    *outBuffer,
    size_t   outSize,
    uint32_t timeoutMs,
    bool     hasTimeout);

#ifdef __cplusplus
} /* extern "C" */
#endif

/* ============================================================================
 * Zone 3: Coroutine Flow-Control Directives (valid inside CelTask & helpers)
 * ============================================================================ */

#define cel_run \
    for (int _cel_trun = (_cel_task_phase == (uint32_t)CEL_TASK_PHASE_RUN) ? 1 : 0; \
         _cel_trun; \
         _cel_trun = 0)

#define cel_cancel \
    for (int _cel_tcanc = (_cel_task_phase == (uint32_t)CEL_TASK_PHASE_CANCEL) ? 1 : 0; \
         _cel_tcanc; \
         _cel_tcanc = 0)

#define cel_yield()       CelTaskYieldCurrent(0u, false)
#define cel_wait(delayMs) CelTaskYieldCurrent((uint32_t)(delayMs), true)
#define cel_task_cancel() CelTaskAbortCurrent()

/* cel_task(TaskName[, args...]) */
#define _CEL_TASK_CALL_0(TaskName)      TaskName()
#define _CEL_TASK_CALL_1(TaskName, ...) TaskName(__VA_ARGS__)
#define cel_task(...) \
    CEL_PP_CAT(_CEL_TASK_CALL_, CEL_PP_HAS_COMMA(__VA_ARGS__))(__VA_ARGS__)

/* Unified cel_await(Type, &outMsg[, timeoutMs]) */
#define _CEL_AWAIT_PICK_3(...)                    _CEL_AWAIT_PICK_3_IMPL(__VA_ARGS__)
#define _CEL_AWAIT_PICK_3_IMPL(_1, _2, _3, N, ...) N

#ifdef __cplusplus
#define _CEL_AWAIT_2(Type, outPtr) \
    ((void)static_cast<Type *>(outPtr), \
     CelTaskAwaitCurrent(CEL_TYPE_ID(Type), static_cast<void *>(outPtr), sizeof(Type), 0u, false))

#define _CEL_AWAIT_3(Type, outPtr, timeoutMs) \
    ((void)static_cast<Type *>(outPtr), \
     CelTaskAwaitCurrent( \
         CEL_TYPE_ID(Type), static_cast<void *>(outPtr), sizeof(Type), \
         static_cast<uint32_t>(timeoutMs), true))
#else
#define _CEL_AWAIT_2(Type, outPtr) \
    ((void)(1 ? (Type *)(outPtr) : (outPtr)), \
     CelTaskAwaitCurrent(CEL_TYPE_ID(Type), (void *)(outPtr), sizeof(Type), 0u, false))

#define _CEL_AWAIT_3(Type, outPtr, timeoutMs) \
    ((void)(1 ? (Type *)(outPtr) : (outPtr)), \
     CelTaskAwaitCurrent( \
         CEL_TYPE_ID(Type), (void *)(outPtr), sizeof(Type), (uint32_t)(timeoutMs), true))
#endif

#define cel_await(...) \
    _CEL_AWAIT_PICK_3(__VA_ARGS__, _CEL_AWAIT_3, _CEL_AWAIT_2, 0, 0)(__VA_ARGS__)

#include "cels/detail/task_codegen.h"

#endif /* CELS_TASK_H */
