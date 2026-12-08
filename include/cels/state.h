/** @file state.h
 * @brief Double-buffered reactive CelState cells, CelData default seeding,
 *        pointer-validated Cel.State.watch(ptr), cel_remember, cel_mutate,
 *        and in-memory CelStateView / CelStateMigrateContext reflection types.
 */
#ifndef CELS_STATE_H
#define CELS_STATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cels/base/platform.h"
#include "cels/data/schema.h"
#include "cels/data/data_macros.h"
#include "cels/session.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CEL_STATE_MAGIC   0x43455354u /* 'CEST' header sentinel preceding frontBuffer */
#define CEL_MAX_WATCHERS  32u
#define CELS_MAX_WATCHERS CEL_MAX_WATCHERS

typedef enum CelStateFlags {
    CEL_STATE_FLAG_NONE         = 0u,
    CEL_STATE_FLAG_POD          = 1u << 0,
    CEL_STATE_FLAG_HAS_POINTERS = 1u << 1,
    CEL_STATE_FLAG_HAS_SCHEMA   = 1u << 2,
    CEL_STATE_FLAG_KEYED        = 1u << 3
} CelStateFlags;

/** 32-byte header immediately preceding frontBuffer (preserves 16B/32B SIMD alignment). */
typedef struct CelStateHeader {
    CelSession *session;   /* 8 B (offset  0) */
    uint64_t    pathKey;   /* 8 B (offset  8) */
    uint64_t    typeId;    /* 8 B (offset 16) */
    uint32_t    magic;     /* 4 B (offset 24): CEL_STATE_MAGIC while active */
    uint32_t    size;      /* 4 B (offset 28): Exact user payload byte size */
} CelStateHeader;

CEL_STATIC_ASSERT(sizeof(CelStateHeader) == 32u, cel_state_header_size_32);

/** 320-byte cache-line-aligned double-buffered reactive state cell carved from session->mem. */
typedef struct CelStateCell {
    uint64_t               cellId;        /* 8 B (offset  0) */
    uint64_t               pathKey;       /* 8 B (offset  8) */
    uint64_t               typeId;        /* 8 B (offset 16) */
    uint64_t               schemaHash;    /* 8 B (offset 24) */
    const CelStructSchema *schema;        /* 8 B (offset 32) */
    void                  *frontBuffer;   /* 8 B (offset 40) */
    void                  *backBuffer;    /* 8 B (offset 48) */
    uint32_t               size;          /* 4 B (offset 56) */
    uint32_t               capacity;      /* 4 B (offset 60) */
    uint32_t               flags;         /* 4 B (offset 64) */
    uint16_t               watcherCount;  /* 2 B (offset 68) */
    bool                   isDirty;       /* 1 B (offset 70) */
    bool                   inUse;         /* 1 B (offset 71) */
    uint64_t               watcherKeys[CEL_MAX_WATCHERS]; /* 256 B -> 328 B total */
} CelStateCell;

/** Read-only snapshot view exposed by Cel.Session.visitStates. */
struct CelStateView {
    uint64_t               cellId;
    uint64_t               pathKey;
    uint64_t               typeId;
    uint64_t               schemaHash;
    size_t                 size;
    const CelStructSchema *schema;
    const void            *data;
    uint32_t               flags;
    uint32_t               _pad0;
};

/** Context passed to optional CelStateMigrateFn hook after CelSchema.migrateFields. */
struct CelStateMigrateContext {
    uint64_t               pathKey;
    uint64_t               typeId;
    const void            *oldBytes;
    size_t                 oldSize;
    const CelStructSchema *oldSchema;
    void                  *newBytes;
    size_t                 newSize;
    const CelStructSchema *newSchema;
    uint32_t               autoMigratedFieldCount;
    uint32_t               flags;
};

typedef void (*CelSlotCleanupFn)(void *slotPtr, CelSession *session);

/** Zone-2 Cel.State service table. */
typedef struct CelStateApi {
    /** Validates a live frontBuffer pointer in the active session and subscribes the active group. */
    const void *(*watch)(const void *state);
} CelStateApi;

void       *CelStateResolveInstance(
    CelSession            *session,
    uint64_t               typeId,
    size_t                 size,
    const void            *initVal,
    const CelStructSchema *schema);
const void *CelStateWatchInstance(CelSession *session, const void *ptr);
const void *CelStateWatchAmbient(const void *state);
void       *CelStateMutateInstance(void *ptr);

/* C++20 overlay compatibility alias */
CEL_INLINE void *CelMutateStateInstance(void *ptr) {
    return CelStateMutateInstance(ptr);
}

#define CEL_STATE_API_INIT { CelStateWatchAmbient }

#ifdef __cplusplus
} /* extern "C" */
#endif

/* ============================================================================
 * Zone 3: cel_state(Type[, .field = val, ...]), cel_remember & cel_mutate
 * ============================================================================ */

#define _CEL_STATE_0(Type) \
    ((Type *)CelStateResolveInstance( \
        CelSessionCurrent(), \
        CelSchema.typeId(cel_schema(Type)), \
        sizeof(Type), \
        &_CelDefaults_##Type, \
        cel_schema(Type)))

#ifdef __cplusplus
#define _CEL_STATE_1(Type, ...) \
    ([&]() -> Type * { \
        const Type _cel_st_init = CelInit(Type, __VA_ARGS__); \
        return static_cast<Type *>(CelStateResolveInstance( \
            CelSessionCurrent(), \
            CelSchema.typeId(cel_schema(Type)), \
            sizeof(Type), \
            &_cel_st_init, \
            cel_schema(Type))); \
    }())
#else
#define _CEL_STATE_1(Type, ...) \
    __extension__ ({ \
        const Type _cel_st_init = CelInit(Type, __VA_ARGS__); \
        (Type *)CelStateResolveInstance( \
            CelSessionCurrent(), \
            CelSchema.typeId(cel_schema(Type)), \
            sizeof(Type), \
            &_cel_st_init, \
            cel_schema(Type)); \
    })
#endif

#define cel_state(...) \
    CEL_PP_CAT(_CEL_STATE_, CEL_PP_HAS_COMMA(__VA_ARGS__))(__VA_ARGS__)

/* Optional raw POD state allocation for non-CelData structs */
#define cel_state_raw(Type, initPtrOrNull) \
    ((Type *)CelStateResolveInstance( \
        CelSessionCurrent(), CEL_ID(#Type), sizeof(Type), (const Type *)(initPtrOrNull), NULL))

/* Per-group non-moving slot memory: cel_remember(Type, initExpr[, onDestroyFn]) */
#define _CEL_REM_PICK_3(...)                    _CEL_REM_PICK_3_IMPL(__VA_ARGS__)
#define _CEL_REM_PICK_3_IMPL(_1, _2, _3, N, ...) N

#ifdef __cplusplus
#define _CEL_REMEMBER_2(Type, initExpr) \
    ([&]() -> Type * { \
        const Type _cel_rem_init = initExpr; \
        return static_cast<Type *>(_CelSessionResolveSlot( \
            CelSessionCurrent(), CEL_ID(#Type), sizeof(Type), &_cel_rem_init, NULL, NULL)); \
    }())

#define _CEL_REMEMBER_3(Type, initExpr, onDestroyFn) \
    ([&]() -> Type * { \
        const Type _cel_rem_init = initExpr; \
        return static_cast<Type *>(_CelSessionResolveSlot( \
            CelSessionCurrent(), CEL_ID(#Type), sizeof(Type), &_cel_rem_init, NULL, \
            (CelSlotCleanupFn)(onDestroyFn))); \
    }())
#else
#define _CEL_REMEMBER_2(Type, initExpr) \
    __extension__ ({ \
        const Type _cel_rem_init = initExpr; \
        (Type *)_CelSessionResolveSlot( \
            CelSessionCurrent(), CEL_ID(#Type), sizeof(Type), &_cel_rem_init, NULL, NULL); \
    })

#define _CEL_REMEMBER_3(Type, initExpr, onDestroyFn) \
    __extension__ ({ \
        const Type _cel_rem_init = initExpr; \
        (Type *)_CelSessionResolveSlot( \
            CelSessionCurrent(), CEL_ID(#Type), sizeof(Type), &_cel_rem_init, NULL, \
            (CelSlotCleanupFn)(onDestroyFn)); \
    })
#endif

#define cel_remember(...) \
    _CEL_REM_PICK_3(__VA_ARGS__, _CEL_REMEMBER_3, _CEL_REMEMBER_2, 0, 0)(__VA_ARGS__)

/* Staged back-buffer mutation (C99 binds `this`; C++20 uses `cels::mutate` in <cels/cels.hpp>) */
#ifndef __cplusplus
#define cel_mutate(statePtr) \
    for (__typeof__(*(statePtr)) *this = \
             (__typeof__(*(statePtr)) *)CelStateMutateInstance((void *)(uintptr_t)(const void *)(statePtr)); \
         this != NULL; \
         this = NULL)
#endif

#endif /* CELS_STATE_H */
