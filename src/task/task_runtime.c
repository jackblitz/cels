/** @file task_runtime.c
 * @brief Stackful cooperative CelTask coroutine scheduler, deterministic dtMs
 *        cel_wait / cel_yield suspension, cel_task_cancel(), and LIFO unmount
 *        cel_cancel teardown.
 */
#define CELS_NO_KWARGS 1
#include "task_internal.h"

#if defined(CELS_ENABLE_TASKS) && CELS_ENABLE_TASKS

static CEL_THREAD_LOCAL CelTaskState *s_tlsActiveTask        = NULL;
static CEL_THREAD_LOCAL CelSession   *s_tlsActiveTaskSession = NULL;

CelTaskState *_CelTaskGetActiveState(void) {
    return s_tlsActiveTask;
}

CelSession *_CelTaskGetActiveSession(void) {
    return s_tlsActiveTaskSession;
}

void _CelTaskSuspendToCaller(CelTaskState *state) {
    if (state != NULL && state->callerFiber != NULL) {
        _CelFiberSwitch(state->callerFiber);
    }
}

static void _CelRunTaskCancelHookOnce(CelSession *session, CelTaskState *state) {
    if (state == NULL || state->cancelHookRan) {
        return;
    }
    state->cancelHookRan = true;
    if (session != NULL) {
        _CelTaskCancelWaitersForGroup(session, state->groupId);
    }
    if (state->cancelFn != NULL) {
        const bool prevExec = (session != NULL) ? session->isExecutingTask : false;
        if (session != NULL) {
            session->isExecutingTask = true;
        }
        state->cancelFn(state->boxPtr);
        if (session != NULL) {
            session->isExecutingTask = prevExec;
        }
    }
}

CelTaskStatus _CelTaskEnterAndStep(
    CelSession     *session,
    CelTaskState   *state,
    CelFiberEntryFn fiberFn,
    void           *boxPtr)
{
    if (session == NULL || state == NULL || fiberFn == NULL) {
        return (CelTaskStatus){ false, false, false };
    }

    const uint64_t currentGroupId = _CelSessionCurrentGroupId(session);
    if (!state->isInitialized) {
        state->groupId        = currentGroupId;
        state->isInitialized  = true;
        state->isRunning      = true;
        state->isDone         = false;
        state->isCancelled    = false;
        state->cancelHookRan  = false;
        state->isWaitingTimer = false;
        state->isYieldedOnce  = false;
    } else if (currentGroupId != 0u) {
        state->groupId = currentGroupId;
    }

    if (state->isDone || state->isCancelled) {
        return (CelTaskStatus){ false, state->isDone, state->isCancelled };
    }

    if (state->isYieldedOnce) {
        if (session->stepEpoch == state->lastYieldEpoch) {
            _CelSessionInvalidateKey(session, state->groupId);
            return (CelTaskStatus){ true, false, false };
        }
        state->isYieldedOnce = false;
    }

    if (state->isWaitingTimer) {
        if (session->elapsedClockMs + 1e-6 < state->wakeAtMs) {
            _CelSessionInvalidateKey(session, state->groupId);
            return (CelTaskStatus){ true, false, false };
        }
        state->isWaitingTimer = false;
    }

    if (_CelTaskEventShouldWait(session, state->groupId)) {
        return (CelTaskStatus){ true, false, false };
    }

    if (!_CelFiberInitThread()) {
        (void)CelError.report(
            CEL_ERR_STATE, "cels.task", cel_source_here(),
            "Failed to initialize thread fiber context for CelTask");
        state->isCancelled = true;
        state->isRunning   = false;
        return (CelTaskStatus){ false, false, true };
    }

    if (state->taskFiber == NULL) {
        state->taskFiber = _CelFiberCreate(fiberFn, boxPtr, 4096u, 65536u);
        if (state->taskFiber == NULL) {
            (void)CelError.report(
                CEL_ERR_OUT_OF_MEMORY, "cels.task", cel_source_here(),
                "Failed to allocate stackful fiber for CelTask");
            state->isCancelled = true;
            state->isRunning   = false;
            return (CelTaskStatus){ false, false, true };
        }
    }

    CelTaskState *const prevTask     = s_tlsActiveTask;
    CelSession *const   prevTaskSess = s_tlsActiveTaskSession;
    const bool          prevExec     = session->isExecutingTask;

    state->callerFiber       = _CelFiberGetCurrent();
    state->isRunning         = true;
    s_tlsActiveTask          = state;
    s_tlsActiveTaskSession   = session;
    session->isExecutingTask = true;

    _CelFiberSwitch(state->taskFiber);

    session->isExecutingTask = prevExec;
    s_tlsActiveTask          = prevTask;
    s_tlsActiveTaskSession   = prevTaskSess;

    if (state->isCancelled) {
        _CelRunTaskCancelHookOnce(session, state);
    }

    if (state->isDone || state->isCancelled) {
        state->isRunning = false;
        if (state->taskFiber != NULL) {
            _CelFiberDestroy(state->taskFiber);
            state->taskFiber = NULL;
        }
    }

    return (CelTaskStatus){ state->isRunning, state->isDone, state->isCancelled };
}

void CelTaskYieldCurrent(uint32_t delayMs, bool isTimedWait) {
    CelTaskState *const state = s_tlsActiveTask;
    CelSession *const   sess  = s_tlsActiveTaskSession;
    if (state == NULL || sess == NULL || state->callerFiber == NULL) {
        (void)CelError.report(
            CEL_ERR_STATE, "cels.task", cel_source_here(),
            "cel_wait / cel_yield must be called inside an active CelTask cel_run body");
        return;
    }

    state->isYieldedOnce  = true;
    state->lastYieldEpoch = sess->stepEpoch;
    if (isTimedWait && delayMs > 0u) {
        state->isWaitingTimer = true;
        state->wakeAtMs       = sess->elapsedClockMs + (double)delayMs;
    }
    _CelSessionInvalidateKey(sess, state->groupId);
    _CelFiberSwitch(state->callerFiber);
}

void CelTaskAbortCurrent(void) {
    CelTaskState *const state = s_tlsActiveTask;
    CelSession *const   sess  = s_tlsActiveTaskSession;
    if (state == NULL || state->callerFiber == NULL) {
        (void)CelError.report(
            CEL_ERR_STATE, "cels.task", cel_source_here(),
            "cel_task_cancel must be called inside an active CelTask cel_run body");
        return;
    }

    state->isCancelled    = true;
    state->isRunning      = false;
    state->isWaitingTimer = false;
    state->isYieldedOnce  = false;
    if (sess != NULL) {
        _CelTaskCancelWaitersForGroup(sess, state->groupId);
    }
    _CelFiberSwitch(state->callerFiber);
}

void _CelTaskFinishCurrent(void) {
    CelTaskState *const state = s_tlsActiveTask;
    if (state == NULL || state->callerFiber == NULL) {
        return;
    }
    if (!state->isCancelled) {
        state->isDone    = true;
        state->isRunning = false;
    }
    _CelFiberSwitch(state->callerFiber);
}

void _CelTaskSlotCleanup(void *slotPtr, CelSession *session) {
    if (slotPtr == NULL) {
        return;
    }
    CelTaskState *const state = (CelTaskState *)slotPtr;
    if (session != NULL) {
        _CelTaskCancelWaitersForGroup(session, state->groupId);
    }
    if (state->isInitialized && !state->isDone && !state->isCancelled) {
        state->isCancelled = true;
        state->isRunning   = false;
        _CelRunTaskCancelHookOnce(session, state);
    }
    if (state->taskFiber != NULL) {
        _CelFiberDestroy(state->taskFiber);
        state->taskFiber = NULL;
    }
}

#else /* !CELS_ENABLE_TASKS */

CelTaskState *_CelTaskGetActiveState(void) {
    return NULL;
}

CelSession *_CelTaskGetActiveSession(void) {
    return NULL;
}

void _CelTaskSuspendToCaller(CelTaskState *state) {
    (void)state;
}

CelTaskStatus _CelTaskEnterAndStep(
    CelSession     *session,
    CelTaskState   *state,
    CelFiberEntryFn fiberFn,
    void           *boxPtr)
{
    (void)session;
    (void)state;
    (void)fiberFn;
    (void)boxPtr;
    (void)CelError.report(
        CEL_ERR_UNSUPPORTED, "cels.task", cel_source_here(),
        "CelTask coroutines are disabled in this build (CELS_ENABLE_TASKS=0)");
    return (CelTaskStatus){ false, false, true };
}

void CelTaskYieldCurrent(uint32_t delayMs, bool isTimedWait) {
    (void)delayMs;
    (void)isTimedWait;
    (void)CelError.report(
        CEL_ERR_UNSUPPORTED, "cels.task", cel_source_here(),
        "cel_wait / cel_yield unavailable when CELS_ENABLE_TASKS=0");
}

void CelTaskAbortCurrent(void) {
    (void)CelError.report(
        CEL_ERR_UNSUPPORTED, "cels.task", cel_source_here(),
        "cel_task_cancel unavailable when CELS_ENABLE_TASKS=0");
}

void _CelTaskFinishCurrent(void) {}

void _CelTaskSlotCleanup(void *slotPtr, CelSession *session) {
    (void)slotPtr;
    (void)session;
}

#endif /* CELS_ENABLE_TASKS */
