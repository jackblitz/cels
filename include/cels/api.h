/** @file api.h
 * @brief Unified immutable service ABI (CelsApiV1) and Zone-2 Cel.* authoring root.
 *
 * Define CELS_NO_SERVICE_DSL before including <cels/cels.h> when an embedding
 * framework provides an extended Cel service table atop CelsApiV1().
 */
#ifndef CELS_API_H
#define CELS_API_H

#include <stddef.h>
#include <stdint.h>
#include "cels/base/platform.h"
#include "cels/base/error.h"
#include "cels/memory/memory.h"
#include "cels/text/format.h"
#include "cels/data/schema.h"
#include "cels/container/slot_pool.h"
#include "cels/session.h"
#include "cels/state.h"
#include "cels/engine.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Fixed layout for CELS service ABI v1. */
typedef struct CelsApi {
    uint32_t       abiVersion; /**< Service table ABI version (1u). */
    size_t         structSize; /**< Exact sizeof(CelsApi).          */
    CelStateApi    State;
    CelSessionApi  Session;
    CelEngineApi   Engine;
    CelMutexApi    Mutex;
    CelThreadApi   Thread;
    CelErrorApi    Error;
    CelMemoryApi   Memory;
    CelStringApi   String;
    CelSchemaApi   Schema;
    CelSlotPoolApi SlotPool;
} CelsApi;

typedef CelsApi CelApi;

#define CEL_API_V1_INIT { \
    1u, \
    sizeof(CelsApi), \
    CEL_STATE_API_INIT, \
    CEL_SESSION_API_INIT, \
    CEL_ENGINE_API_INIT, \
    CEL_MUTEX_API_INIT, \
    CEL_THREAD_API_INIT, \
    CEL_ERROR_API_INIT, \
    CEL_MEMORY_API_INIT, \
    CEL_STRING_API_INIT, \
    CEL_SCHEMA_API_INIT, \
    CEL_SLOT_POOL_API_INIT \
}

/** Returns the single canonical immutable service table address for embedding hosts. */
const CelsApi *CelsApiV1(void);

CEL_INLINE const CelApi *CelApiV1(void) {
    return CelsApiV1();
}

/* Inline static service table lets -O2 constant-fold CEL_INLINE leaf methods to 0 indirect calls */
static CEL_MAYBE_UNUSED const CelsApi _cel_api_static = CEL_API_V1_INIT;

#if !defined(CELS_NO_SERVICE_DSL) && !defined(CEL_NO_SERVICE_DSL)
    #define Cel _cel_api_static
#endif

/* C99 kwargs helper for 0-arg CelMemory.create(), 1-arg Cel.Session.create(&s),
 * and 2+-arg Cel.Session.create(&s, .profile = ...) / Cel.Engine.create(&e, ...). */
#if !defined(__cplusplus) && !defined(CELS_NO_KWARGS) && !defined(CEL_NO_KWARGS)
    #define _CEL_CREATE_EMPTY_1()            create()
    #define _CEL_CREATE_EMPTY_0(...)         _CEL_CREATE_NONEMPTY(__VA_ARGS__)
    #define _CEL_CREATE_COMMA_0(outPtr)      create((outPtr), CEL_LITERAL(CelRuntimeConfig, CEL_PROFILE_CUSTOM))
    #define _CEL_CREATE_COMMA_1(outPtr, ...) create((outPtr), CEL_OVERRIDE_INIT(CelRuntimeConfig, .profile = CEL_PROFILE_CUSTOM, __VA_ARGS__))
    #define _CEL_CREATE_NONEMPTY(...)        CEL_PP_CAT(_CEL_CREATE_COMMA_, CEL_PP_HAS_COMMA(__VA_ARGS__))(__VA_ARGS__)
    #define create(...)                      CEL_PP_CAT(_CEL_CREATE_EMPTY_, CEL_PP_IS_EMPTY(__VA_ARGS__))(__VA_ARGS__)
#endif

#ifdef __cplusplus
}
#endif

#endif /* CELS_API_H */
