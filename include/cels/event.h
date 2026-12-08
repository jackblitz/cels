/** @file event.h
 * @brief Clean 2-tier messaging: Tier-1 lock-free intra-session signals
 *        (cel_signal / cel_connect) and Tier-2 thread-safe engine broadcasts
 *        (overloaded cel_broadcast / cel_subscribe).
 */
#ifndef CELS_EVENT_H
#define CELS_EVENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cels/base/platform.h"
#include "cels/text/format.h"
#include "cels/data/data_macros.h"

#ifdef __cplusplus
extern "C" {
#endif

struct CelSession;
struct CelEngine;
struct CelSession *CelSessionCurrent(void);

#ifndef CEL_TYPE_ID
    #define CEL_TYPE_ID(Type) CEL_ID(#Type)
#endif

#define CEL_EVENT_MAX_PAYLOAD   128u
#define CEL_MAX_EVENT_CONSUMERS   8u

typedef enum CelEventScope {
    CEL_EVENT_SCOPE_NONE      = 0u,
    CEL_EVENT_SCOPE_SIGNAL    = 1u << 0, /* Tier 1: Intra-session, 0-lock, 0-frame */
    CEL_EVENT_SCOPE_BROADCAST = 1u << 1, /* Tier 2: Cross-session & cross-thread   */
    CEL_EVENT_SCOPE_ANY       = (CEL_EVENT_SCOPE_SIGNAL | CEL_EVENT_SCOPE_BROADCAST)
} CelEventScope;

typedef struct CelEventRecord {
    uint64_t typeId;
    uint64_t consumedKeys[CEL_MAX_EVENT_CONSUMERS];
    uint32_t scope;
    uint32_t size;
    uint32_t readCount;
    uint32_t consumedCount;
    uint8_t  payload[CEL_EVENT_MAX_PAYLOAD];
} CelEventRecord;

typedef struct CelEventListener {
    uint64_t groupId;
    uint64_t typeId;
    uint32_t scopeMask;
    uint32_t _pad0;
} CelEventListener;

typedef struct CelTaskEventWaiter {
    double   deadlineMs;
    uint64_t groupId;
    uint64_t typeId;
    void    *outBuffer;
    size_t   outSize;
    uint32_t scopeMask;
    bool     isWaiting;
    bool     hasTimeout;
    bool     received;
    bool     timedOut;
} CelTaskEventWaiter;

typedef struct CelEventQueue {
    CelEventRecord     *records;
    CelEventListener   *listeners;
    CelTaskEventWaiter *waiters;
    uint32_t            recordCapacity;
    uint32_t            count;
    uint32_t            pollCursor;
    uint32_t            listenerCapacity;
    uint32_t            listenerCount;
    uint32_t            waiterCapacity;
    uint32_t            waiterCount;
    uint32_t            _pad0;
} CelEventQueue;

bool CelEventEmitSignal(
    struct CelSession *session,
    uint64_t           typeId,
    const void        *payload,
    size_t             size);

bool CelEventEmitBroadcast(
    struct CelEngine *explicitEngine,
    uint64_t          typeId,
    const void       *payload,
    size_t            size);

const void *CelEventPollBegin(
    struct CelSession *session,
    uint64_t           typeId,
    uint32_t           scopeMask);

const void *CelEventPollNext(
    struct CelSession *session,
    uint64_t           typeId,
    uint32_t           scopeMask);

void CelEventPollEnd(struct CelSession *session);

#ifdef __cplusplus
} /* extern "C" */
#endif

/* ============================================================================
 * Tier 1: Intra-Session Signals (cel_signal <-> cel_connect)
 * ============================================================================ */

#define _CEL_EVENT_PICK_2(...)                 _CEL_EVENT_PICK_2_IMPL(__VA_ARGS__)
#define _CEL_EVENT_PICK_2_IMPL(_1, _2, N, ...) N

#define _CEL_SIG_EMIT_0(Type) \
    (void)CelEventEmitSignal( \
        CelSessionCurrent(), CEL_TYPE_ID(Type), &_CelDefaults_##Type, sizeof(Type))

#define _CEL_SIG_EMIT_1(Type, ...) \
    do { \
        const Type _cel_sig_val = CelInit(Type, __VA_ARGS__); \
        (void)CelEventEmitSignal( \
            CelSessionCurrent(), CEL_TYPE_ID(Type), &_cel_sig_val, sizeof(Type)); \
    } while (0)

#define cel_signal(...) \
    CEL_PP_CAT(_CEL_SIG_EMIT_, CEL_PP_HAS_COMMA(__VA_ARGS__))(__VA_ARGS__)

#define _CEL_EVENT_LOOP_2(scopeMask, Type, var) \
    for (int _cel_ev_guard = 1; \
         _cel_ev_guard; \
         _cel_ev_guard = 0, CelEventPollEnd(CelSessionCurrent())) \
        for (CEL_MAYBE_UNUSED const Type *var = \
                 (const Type *)CelEventPollBegin(CelSessionCurrent(), CEL_TYPE_ID(Type), (scopeMask)); \
             var != NULL; \
             var = (const Type *)CelEventPollNext(CelSessionCurrent(), CEL_TYPE_ID(Type), (scopeMask)))

#define _CEL_EVENT_LOOP_1(scopeMask, Type) \
    _CEL_EVENT_LOOP_2((scopeMask), Type, _cel_ev_unused)

#define _CEL_CONNECT_2(Type, var) _CEL_EVENT_LOOP_2((uint32_t)CEL_EVENT_SCOPE_SIGNAL, Type, var)
#define _CEL_CONNECT_1(Type)      _CEL_EVENT_LOOP_1((uint32_t)CEL_EVENT_SCOPE_SIGNAL, Type)

#define cel_connect(...) \
    _CEL_EVENT_PICK_2(__VA_ARGS__, _CEL_CONNECT_2, _CEL_CONNECT_1, 0)(__VA_ARGS__)

/* ============================================================================
 * Tier 2: Cross-Session / Cross-Thread Broadcasts (cel_broadcast <-> cel_subscribe)
 *   - Ambient form:  cel_broadcast(Type[, .field = val, ...])
 *   - Explicit form: cel_broadcast((&engine), Type[, .field = val, ...])
 * ============================================================================ */

#define _CEL_BCAST_UNPAREN_IMPL(...) __VA_ARGS__
#define _CEL_BCAST_UNPAREN(x)        _CEL_BCAST_UNPAREN_IMPL x
#define _CEL_BCAST_FIRST_ARG(x, ...) x

#define _CEL_BCAST_PAYLOAD_0(engPtr, Type) \
    (void)CelEventEmitBroadcast( \
        (engPtr), CEL_TYPE_ID(Type), &_CelDefaults_##Type, sizeof(Type))

#define _CEL_BCAST_PAYLOAD_1(engPtr, Type, ...) \
    do { \
        const Type _cel_bcast_val = CelInit(Type, __VA_ARGS__); \
        (void)CelEventEmitBroadcast( \
            (engPtr), CEL_TYPE_ID(Type), &_cel_bcast_val, sizeof(Type)); \
    } while (0)

#define _CEL_BCAST_DISPATCH(engPtr, ...) \
    CEL_PP_CAT(_CEL_BCAST_PAYLOAD_, CEL_PP_HAS_COMMA(__VA_ARGS__))(engPtr, __VA_ARGS__)

#define _CEL_BCAST_ROUTE_1(parenEngine, ...) \
    _CEL_BCAST_DISPATCH((_CEL_BCAST_UNPAREN(parenEngine)), __VA_ARGS__)

#define _CEL_BCAST_ROUTE_0(...) \
    _CEL_BCAST_DISPATCH(NULL, __VA_ARGS__)

#define cel_broadcast(...) \
    CEL_PP_CAT(_CEL_BCAST_ROUTE_, CEL_PP_IS_PAREN(_CEL_BCAST_FIRST_ARG(__VA_ARGS__, 0)))(__VA_ARGS__)

#define _CEL_SUBSCRIBE_2(Type, var) _CEL_EVENT_LOOP_2((uint32_t)CEL_EVENT_SCOPE_BROADCAST, Type, var)
#define _CEL_SUBSCRIBE_1(Type)      _CEL_EVENT_LOOP_1((uint32_t)CEL_EVENT_SCOPE_BROADCAST, Type)

#define cel_subscribe(...) \
    _CEL_EVENT_PICK_2(__VA_ARGS__, _CEL_SUBSCRIBE_2, _CEL_SUBSCRIBE_1, 0)(__VA_ARGS__)

#endif /* CELS_EVENT_H */
