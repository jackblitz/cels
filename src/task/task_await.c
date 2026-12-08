/** @file task_await.c
 * @brief Unified cel_await(Type, &out[, timeoutMs]) coroutine event suspension,
 *        signal/broadcast waiter wakeups, and deterministic session->elapsedClockMs
 *        timeout expiration.
 */
#define CELS_NO_KWARGS 1
#include "task_internal.h"

void _CelTaskNotifyEventWaiters(CelSession *session, CelEventRecord *rec) {
#if defined(CELS_ENABLE_TASKS) && CELS_ENABLE_TASKS
    if (session == NULL || rec == NULL || rec->typeId == 0u) {
        return;
    }
    CelEventQueue *const q = &session->eventQueue;
    for (uint32_t i = 0u; i < q->waiterCount; ++i) {
        CelTaskEventWaiter *const w = &q->waiters[i];
        if (w->isWaiting && w->typeId == rec->typeId && (w->scopeMask & rec->scope) != 0u) {
            if (w->outBuffer != NULL && rec->size > 0u) {
                const size_t copyBytes = ((size_t)rec->size < w->outSize) ? (size_t)rec->size : w->outSize;
                memcpy(w->outBuffer, rec->payload, copyBytes);
            }
            if (w->groupId != 0u && rec->consumedCount < CEL_MAX_EVENT_CONSUMERS) {
                rec->consumedKeys[rec->consumedCount++] = w->groupId;
            }
            rec->readCount += 1u;
            w->received     = true;
            w->timedOut     = false;
            w->isWaiting    = false;
            _CelSessionInvalidateKeyImmediate(session, w->groupId);
        }
    }
#else
    (void)session;
    (void)rec;
#endif
}

void _CelTaskCancelWaitersForGroup(CelSession *session, uint64_t groupId) {
#if defined(CELS_ENABLE_TASKS) && CELS_ENABLE_TASKS
    if (session == NULL || groupId == 0u) {
        return;
    }
    CelEventQueue *const q = &session->eventQueue;
    for (uint32_t i = 0u; i < q->waiterCount;) {
        if (q->waiters[i].groupId == groupId) {
            q->waiterCount -= 1u;
            memmove(&q->waiters[i],
                    &q->waiters[i + 1u],
                    (size_t)(q->waiterCount - i) * sizeof(CelTaskEventWaiter));
            continue;
        }
        ++i;
    }
#else
    (void)session;
    (void)groupId;
#endif
}

bool _CelTaskEventShouldWait(CelSession *session, uint64_t groupId) {
#if defined(CELS_ENABLE_TASKS) && CELS_ENABLE_TASKS
    if (session == NULL || groupId == 0u) {
        return false;
    }
    CelEventQueue *const q = &session->eventQueue;
    for (uint32_t i = 0u; i < q->waiterCount; ++i) {
        CelTaskEventWaiter *const w = &q->waiters[i];
        if (w->groupId == groupId && w->isWaiting) {
            if (w->hasTimeout && (session->elapsedClockMs + 1e-6 >= w->deadlineMs)) {
                w->timedOut  = true;
                w->isWaiting = false;
                return false;
            }
            if (w->hasTimeout) {
                _CelSessionInvalidateKey(session, groupId);
            }
            return true;
        }
    }
    return false;
#else
    (void)session;
    (void)groupId;
    return false;
#endif
}

bool CelTaskAwaitCurrent(
    uint64_t typeId,
    void    *outBuffer,
    size_t   outSize,
    uint32_t timeoutMs,
    bool     hasTimeout)
{
#if defined(CELS_ENABLE_TASKS) && CELS_ENABLE_TASKS
    CelTaskState *const state   = _CelTaskGetActiveState();
    CelSession *const   session = _CelTaskGetActiveSession();
    if (state == NULL || session == NULL || state->callerFiber == NULL || typeId == 0u) {
        (void)CelError.report(
            CEL_ERR_STATE, "cels.task", cel_source_here(),
            "cel_await must be called inside an active CelTask cel_run body");
        return false;
    }

    const uint64_t       gid = state->groupId;
    CelEventQueue *const q   = &session->eventQueue;

    /* 1. Fast path: consume an unconsumed matching event already queued in this frame */
    for (uint32_t i = 0u; i < q->count; ++i) {
        CelEventRecord *const rec = &q->records[i];
        if (rec->typeId != typeId ||
            (rec->scope & (uint32_t)CEL_EVENT_SCOPE_ANY) == 0u) {
            continue;
        }
        bool alreadyConsumed = false;
        for (uint32_t c = 0u; c < rec->consumedCount; ++c) {
            if (rec->consumedKeys[c] == gid) {
                alreadyConsumed = true;
                break;
            }
        }
        if (alreadyConsumed) {
            continue;
        }
        if (gid != 0u && rec->consumedCount < CEL_MAX_EVENT_CONSUMERS) {
            rec->consumedKeys[rec->consumedCount++] = gid;
        }
        if (outBuffer != NULL && rec->size > 0u) {
            const size_t copyBytes = ((size_t)rec->size < outSize) ? (size_t)rec->size : outSize;
            memcpy(outBuffer, rec->payload, copyBytes);
        }
        rec->readCount += 1u;
        return true;
    }

    /* 2. Register or update waiter entry for this task group */
    CelTaskEventWaiter *waiter = NULL;
    for (uint32_t i = 0u; i < q->waiterCount; ++i) {
        if (q->waiters[i].groupId == gid) {
            waiter = &q->waiters[i];
            break;
        }
    }
    if (waiter == NULL) {
        if (q->waiterCount >= q->waiterCapacity) {
            (void)CelError.report(
                CEL_ERR_CAPACITY, "cels.task", cel_source_here(),
                "Session task event waiter capacity (%u) exhausted", q->waiterCapacity);
            return false;
        }
        waiter = &q->waiters[q->waiterCount++];
    }

    *waiter = (CelTaskEventWaiter){
        hasTimeout ? (session->elapsedClockMs + (double)timeoutMs) : 0.0,
        gid,
        typeId,
        outBuffer,
        outSize,
        (uint32_t)CEL_EVENT_SCOPE_ANY,
        true,
        hasTimeout,
        false,
        false
    };

    if (hasTimeout) {
        _CelSessionInvalidateKey(session, gid);
    }

    _CelTaskSuspendToCaller(state);

    /* Re-locate waiter after fiber resume */
    for (uint32_t i = 0u; i < q->waiterCount; ++i) {
        if (q->waiters[i].groupId == gid) {
            return q->waiters[i].received && !q->waiters[i].timedOut;
        }
    }
    return false;
#else
    (void)typeId;
    (void)outBuffer;
    (void)outSize;
    (void)timeoutMs;
    (void)hasTimeout;
    (void)CelError.report(
        CEL_ERR_UNSUPPORTED, "cels.task", cel_source_here(),
        "cel_await unavailable when CELS_ENABLE_TASKS=0");
    return false;
#endif
}
