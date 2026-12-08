/** @file event_queue.c
 * @brief Tier-1 intra-session signal queue (cel_signal / cel_connect) and Tier-2
 *        engine/session broadcast delivery & polling (cel_broadcast / cel_subscribe).
 */
#define CELS_NO_KWARGS 1
#include "../session/session_internal.h"
#include "cels/engine.h"

void _CelEventQueueReset(CelEventQueue *queue) {
    if (queue == NULL) {
        return;
    }
    queue->count      = 0u;
    queue->pollCursor = 0u;
}

void _CelEventUnsubscribeGroup(CelSession *session, uint64_t groupId) {
    if (session == NULL || groupId == 0u) {
        return;
    }
    CelEventQueue *const q = &session->eventQueue;
    for (uint32_t i = 0u; i < q->listenerCount;) {
        if (q->listeners[i].groupId == groupId) {
            q->listenerCount -= 1u;
            memmove(&q->listeners[i],
                    &q->listeners[i + 1u],
                    (size_t)(q->listenerCount - i) * sizeof(CelEventListener));
            continue;
        }
        ++i;
    }
    _CelTaskCancelWaitersForGroup(session, groupId);
}

static void _CelRegisterEventListener(
    CelSession *session,
    uint64_t    typeId,
    uint32_t    scopeMask)
{
    if (session == NULL || typeId == 0u) {
        return;
    }
    const uint64_t currentGroupId = _CelSessionCurrentGroupId(session);
    if (currentGroupId == 0u) {
        return;
    }

    CelEventQueue *const q = &session->eventQueue;
    for (uint32_t i = 0u; i < q->listenerCount; ++i) {
        if (q->listeners[i].groupId == currentGroupId &&
            q->listeners[i].typeId == typeId) {
            q->listeners[i].scopeMask |= scopeMask;
            return;
        }
    }

    if (q->listenerCount >= q->listenerCapacity) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.event", cel_source_here(),
            "Session event listener capacity (%u) exhausted", q->listenerCapacity);
        return;
    }

    q->listeners[q->listenerCount++] = (CelEventListener){
        currentGroupId, typeId, scopeMask, 0u
    };
}

static CelEventRecord *_CelEnqueueSessionRecord(
    CelSession *session,
    uint64_t    typeId,
    uint32_t    scope,
    const void *payload,
    size_t      size)
{
    if (size > CEL_EVENT_MAX_PAYLOAD) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.event", cel_source_here(),
            "Event payload size (%zu B) exceeds CEL_EVENT_MAX_PAYLOAD (%u B)",
            size, (unsigned)CEL_EVENT_MAX_PAYLOAD);
        return NULL;
    }

    CelEventQueue *const q = &session->eventQueue;
    if (q->count >= q->recordCapacity) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.event", cel_source_here(),
            "Session event record queue capacity (%u) exhausted", q->recordCapacity);
        return NULL;
    }

    CelEventRecord *const rec = &q->records[q->count++];
    memset(rec, 0, sizeof(*rec));
    rec->typeId = typeId;
    rec->scope  = scope;
    rec->size   = (uint32_t)size;
    if (payload != NULL && size > 0u) {
        memcpy(rec->payload, payload, size);
    }
    return rec;
}

bool CelEventEmitSignal(
    CelSession *session,
    uint64_t    typeId,
    const void *payload,
    size_t      size)
{
    if (session == NULL) {
        session = CelSessionCurrent();
    }
    if (session == NULL || session->magic != CEL_SESSION_MAGIC || typeId == 0u) {
        (void)CelError.report(
            (typeId == 0u) ? CEL_ERR_INVALID_ARG : CEL_ERR_STATE,
            "cels.event", cel_source_here(),
            "cel_signal requires an active CelSession and non-zero event typeId");
        return false;
    }

    CelEventRecord *const rec = _CelEnqueueSessionRecord(
        session, typeId, (uint32_t)CEL_EVENT_SCOPE_SIGNAL, payload, size);
    if (rec == NULL) {
        return false;
    }

    _CelTaskNotifyEventWaiters(session, rec);

    const CelEventQueue *const q = &session->eventQueue;
    bool invalidatedAny = false;
    for (uint32_t i = 0u; i < q->listenerCount; ++i) {
        if (q->listeners[i].typeId == typeId &&
            (q->listeners[i].scopeMask & (uint32_t)CEL_EVENT_SCOPE_SIGNAL) != 0u) {
            _CelSessionInvalidateKeyImmediate(session, q->listeners[i].groupId);
            invalidatedAny = true;
        }
    }

    if (!invalidatedAny && !session->hasComposedOnce && session->attachedCount > 0u) {
        _CelSessionInvalidateKey(session, session->attachedRoots[0].key);
    }
    return true;
}

void _CelEventDeliverBroadcastToSession(
    CelSession *session,
    uint64_t    typeId,
    const void *payload,
    size_t      size)
{
    if (session == NULL || session->magic != CEL_SESSION_MAGIC || typeId == 0u) {
        return;
    }

    CelEventRecord *const rec = _CelEnqueueSessionRecord(
        session, typeId, (uint32_t)CEL_EVENT_SCOPE_BROADCAST, payload, size);
    if (rec == NULL) {
        return;
    }

    _CelTaskNotifyEventWaiters(session, rec);

    const CelEventQueue *const q = &session->eventQueue;
    bool invalidatedAny = false;
    for (uint32_t i = 0u; i < q->listenerCount; ++i) {
        if (q->listeners[i].typeId == typeId &&
            (q->listeners[i].scopeMask & (uint32_t)CEL_EVENT_SCOPE_BROADCAST) != 0u) {
            _CelSessionInvalidateKeyImmediate(session, q->listeners[i].groupId);
            invalidatedAny = true;
        }
    }

    if (!invalidatedAny && !session->hasComposedOnce && session->attachedCount > 0u) {
        _CelSessionInvalidateKey(session, session->attachedRoots[0].key);
    }
}

bool CelEventEmitBroadcast(
    CelEngine  *explicitEngine,
    uint64_t    typeId,
    const void *payload,
    size_t      size)
{
    if (typeId == 0u || size > CEL_EVENT_MAX_PAYLOAD) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.event", cel_source_here(),
            "cel_broadcast received invalid typeId or oversized payload (%zu B > %u B)",
            size, (unsigned)CEL_EVENT_MAX_PAYLOAD);
        return false;
    }

    CelEngine *eng = explicitEngine;
    if (eng == NULL) {
        const CelSession *const cur = CelSessionCurrent();
        if (cur != NULL && cur->magic == CEL_SESSION_MAGIC && cur->engine != NULL) {
            eng = cur->engine;
        } else {
            eng = _CelEngineCurrent();
        }
    }

    if (eng != NULL) {
        return _CelEngineBroadcast(eng, typeId, payload, size) == CEL_OK;
    }

    CelSession *const localSession = CelSessionCurrent();
    if (localSession != NULL && localSession->magic == CEL_SESSION_MAGIC) {
        _CelEventDeliverBroadcastToSession(localSession, typeId, payload, size);
        return true;
    }

    (void)CelError.report(
        CEL_ERR_STATE, "cels.event", cel_source_here(),
        "cel_broadcast called without an ambient CelEngine/CelSession; pass (&engine) on foreign threads");
    return false;
}

static const void *_CelPollFromIndex(
    CelSession *session,
    uint64_t    typeId,
    uint32_t    scopeMask,
    uint32_t    startIdx)
{
    const uint64_t       currentGroupId = _CelSessionCurrentGroupId(session);
    CelEventQueue *const q              = &session->eventQueue;

    for (uint32_t i = startIdx; i < q->count; ++i) {
        CelEventRecord *const rec = &q->records[i];
        if (rec->typeId != typeId || (rec->scope & scopeMask) == 0u) {
            continue;
        }

        bool alreadyConsumed = false;
        for (uint32_t c = 0u; c < rec->consumedCount; ++c) {
            if (rec->consumedKeys[c] == currentGroupId) {
                alreadyConsumed = true;
                break;
            }
        }
        if (alreadyConsumed) {
            continue;
        }

        if (currentGroupId != 0u && rec->consumedCount < CEL_MAX_EVENT_CONSUMERS) {
            rec->consumedKeys[rec->consumedCount++] = currentGroupId;
        }
        q->pollCursor   = i;
        rec->readCount += 1u;
        return rec->payload;
    }
    return NULL;
}

const void *CelEventPollBegin(
    CelSession *session,
    uint64_t    typeId,
    uint32_t    scopeMask)
{
    if (session == NULL) {
        session = CelSessionCurrent();
    }
    if (session == NULL || session->magic != CEL_SESSION_MAGIC) {
        return NULL;
    }

    /* Unconditionally balanced by CelEventPollEnd in _CEL_EVENT_LOOP_2 */
    session->eventHandlerDepth += 1u;
    _CelRegisterEventListener(session, typeId, scopeMask);
    return _CelPollFromIndex(session, typeId, scopeMask, 0u);
}

const void *CelEventPollNext(
    CelSession *session,
    uint64_t    typeId,
    uint32_t    scopeMask)
{
    if (session == NULL) {
        session = CelSessionCurrent();
    }
    if (session == NULL || session->magic != CEL_SESSION_MAGIC) {
        return NULL;
    }
    return _CelPollFromIndex(session, typeId, scopeMask, session->eventQueue.pollCursor + 1u);
}

void CelEventPollEnd(CelSession *session) {
    if (session == NULL) {
        session = CelSessionCurrent();
    }
    if (session != NULL && session->eventHandlerDepth > 0u) {
        session->eventHandlerDepth -= 1u;
    }
}

void _CelEventRetireConsumed(CelSession *session) {
    if (session == NULL) {
        return;
    }
    session->eventQueue.count      = 0u;
    session->eventQueue.pollCursor = 0u;
}
