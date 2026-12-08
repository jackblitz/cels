/** @file engine_broadcast.c
 * @brief Thread-safe monotonic ring-buffer broadcast bus (Cel.Engine.broadcast,
 *        per-session cursor pull, and Cel.Engine.drainBroadcasts).
 */
#define CELS_NO_KWARGS 1
#include "../session/session_internal.h"
#include "cels/engine.h"

CelResult _CelEngineBroadcast(
    CelEngine  *engine,
    CelId       typeId,
    const void *payload,
    size_t      size)
{
    if (engine == NULL || engine->magic != CEL_ENGINE_MAGIC ||
        typeId == 0u || size > CEL_EVENT_MAX_PAYLOAD ||
        (size > 0u && payload == NULL)) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.engine", cel_source_here(),
            "Cel.Engine.broadcast received invalid engine, typeId, or payload (%zu B)", size);
    }

    _CelMutexLock(&engine->broadcastMutex);
    const uint64_t          nextSeq = engine->broadcastWriteSeq + 1u;
    const uint32_t          idx     = (uint32_t)((nextSeq - 1u) % (uint64_t)engine->broadcastCapacity);
    CelBroadcastSlot *const slot    = &engine->broadcastRing[idx];

    memset(&slot->record, 0, sizeof(slot->record));
    slot->record.typeId = typeId;
    slot->record.scope  = (uint32_t)CEL_EVENT_SCOPE_BROADCAST;
    slot->record.size   = (uint32_t)size;
    if (payload != NULL && size > 0u) {
        memcpy(slot->record.payload, payload, size);
    }
    slot->seq                 = nextSeq;
    engine->broadcastWriteSeq = nextSeq;
    _CelMutexUnlock(&engine->broadcastMutex);
    return CEL_OK;
}

void _CelEnginePullSessionBroadcasts(CelEngine *engine, CelSession *session) {
    if (engine == NULL || engine->magic != CEL_ENGINE_MAGIC ||
        session == NULL || session->magic != CEL_SESSION_MAGIC ||
        engine->broadcastRing == NULL || engine->broadcastCapacity == 0u) {
        return;
    }

    _CelMutexLock(&engine->broadcastMutex);
    const uint64_t headSeq = engine->broadcastWriteSeq;
    if (session->lastBroadcastSeq < headSeq) {
        uint64_t seq = session->lastBroadcastSeq;
        const uint64_t minSeq = (headSeq > (uint64_t)engine->broadcastCapacity)
                                    ? (headSeq - (uint64_t)engine->broadcastCapacity)
                                    : 0u;
        if (seq < minSeq) {
            seq = minSeq;
        }
        while (seq < headSeq) {
            const uint32_t idx = (uint32_t)(seq % (uint64_t)engine->broadcastCapacity);
            const CelBroadcastSlot *const slot = &engine->broadcastRing[idx];
            if (slot->seq == (seq + 1u)) {
                _CelEventDeliverBroadcastToSession(
                    session,
                    slot->record.typeId,
                    slot->record.payload,
                    (size_t)slot->record.size);
            }
            ++seq;
        }
        session->lastBroadcastSeq = headSeq;
    }
    _CelMutexUnlock(&engine->broadcastMutex);
}

void _CelEngineDrainBroadcasts(CelEngine *engine) {
    if (engine == NULL || engine->magic != CEL_ENGINE_MAGIC) {
        return;
    }
    _CelEnginePullSessionBroadcasts(engine, &engine->mainSession);
    for (uint32_t i = 0u; i < CEL_MAX_SECONDARY_SESSIONS; ++i) {
        CelEngineWorkerEntry *const w = &engine->workers[i];
        if (w->isUsed && !w->isThreaded && w->session != NULL) {
            _CelEnginePullSessionBroadcasts(engine, w->session);
        }
    }
}
