/** @file transaction.h
 * @brief Lockless double-buffered CelTransactionBatch staging, declarative cel_has
 *        component reconciliation, and cel_stage_* directives in ISO C99 & C++20.
 */
#ifndef CELS_TRANSACTION_H
#define CELS_TRANSACTION_H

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
struct CelSession *CelSessionCurrent(void);

#ifndef CEL_TYPE_ID
    #define CEL_TYPE_ID(Type) CEL_ID(#Type)
#endif

typedef enum CelOpCode {
    CEL_OP_SET    = 1,
    CEL_OP_REMOVE = 2,
    CEL_OP_DELETE = 3,
    CEL_OP_CUSTOM = 4,
    /* Canonical transaction opcode aliases */
    CEL_TX_SET    = CEL_OP_SET,
    CEL_TX_REMOVE = CEL_OP_REMOVE,
    CEL_TX_DELETE = CEL_OP_DELETE,
    CEL_TX_CUSTOM = CEL_OP_CUSTOM
} CelOpCode;

typedef struct CelTransactionOp {
    uint64_t targetId;
    uint64_t typeKey;
    uint32_t opCode;
    uint32_t size;
    uint32_t dataOffset;
    uint32_t _pad0;
} CelTransactionOp;

typedef CelTransactionOp CelTransaction;

CEL_STATIC_ASSERT(sizeof(CelTransactionOp) == 32u, cel_transaction_op_size_32);

typedef struct CelTransactionBatch {
    CelTransactionOp *ops;
    uint8_t          *data;
    uint32_t          opCapacity;
    uint32_t          opCount;
    uint32_t          dataCapacity;
    uint32_t          dataSize;
} CelTransactionBatch;

typedef void (*CelTransactionHandler)(
    CelOpCode   opCode,
    uint64_t    targetId,
    uint64_t    typeKey,
    const void *data,
    size_t      size,
    void       *userData);

bool CelSessionStageSet(
    struct CelSession *session,
    uint64_t           targetId,
    uint64_t           typeKey,
    size_t             size,
    const void        *data);

bool CelSessionStageRemove(
    struct CelSession *session,
    uint64_t           targetId,
    uint64_t           typeKey);

bool CelSessionStageDelete(
    struct CelSession *session,
    uint64_t           targetId);

bool CelSessionStageCustom(
    struct CelSession *session,
    uint32_t           opCode,
    uint64_t           targetId,
    uint64_t           typeKey,
    size_t             size,
    const void        *data);

bool CelSessionDeclareComponent(
    struct CelSession *session,
    uint64_t           typeKey,
    size_t             size,
    const void        *data);

#ifdef __cplusplus
} /* extern "C" */
#endif

/* ============================================================================
 * Zone 3: Declarative Component Reconciliation (cel_has) & Staging (cel_stage_*)
 * ============================================================================ */

#define _CEL_HAS_0(Type) \
    (void)CelSessionDeclareComponent( \
        CelSessionCurrent(), CEL_TYPE_ID(Type), sizeof(Type), &_CelDefaults_##Type)

#define _CEL_HAS_1(Type, ...) \
    do { \
        const Type _cel_has_val = CelInit(Type, __VA_ARGS__); \
        (void)CelSessionDeclareComponent( \
            CelSessionCurrent(), CEL_TYPE_ID(Type), sizeof(Type), &_cel_has_val); \
    } while (0)

#define cel_has(...) \
    CEL_PP_CAT(_CEL_HAS_, CEL_PP_HAS_COMMA(__VA_ARGS__))(__VA_ARGS__)

#define _CEL_STAGE_SET_0(targetId, Type) \
    CelSessionStageSet( \
        CelSessionCurrent(), (uint64_t)(targetId), CEL_TYPE_ID(Type), \
        sizeof(Type), &_CelDefaults_##Type)

#ifdef __cplusplus
#define _CEL_STAGE_SET_1(targetId, Type, ...) \
    ([&]() -> bool { \
        const Type _cel_tx_val = CelInit(Type, __VA_ARGS__); \
        return CelSessionStageSet( \
            CelSessionCurrent(), static_cast<uint64_t>(targetId), CEL_TYPE_ID(Type), \
            sizeof(Type), &_cel_tx_val); \
    }())

#define _CEL_STAGE_CUSTOM_1(opCode, targetId, Type, ...) \
    ([&]() -> bool { \
        const Type _cel_txc_val = CelInit(Type, __VA_ARGS__); \
        return CelSessionStageCustom( \
            CelSessionCurrent(), static_cast<uint32_t>(opCode), \
            static_cast<uint64_t>(targetId), CEL_TYPE_ID(Type), \
            sizeof(Type), &_cel_txc_val); \
    }())
#else
#define _CEL_STAGE_SET_1(targetId, Type, ...) \
    __extension__ ({ \
        const Type _cel_tx_val = CelInit(Type, __VA_ARGS__); \
        CelSessionStageSet( \
            CelSessionCurrent(), (uint64_t)(targetId), CEL_TYPE_ID(Type), \
            sizeof(Type), &_cel_tx_val); \
    })

#define _CEL_STAGE_CUSTOM_1(opCode, targetId, Type, ...) \
    __extension__ ({ \
        const Type _cel_txc_val = CelInit(Type, __VA_ARGS__); \
        CelSessionStageCustom( \
            CelSessionCurrent(), (uint32_t)(opCode), (uint64_t)(targetId), \
            CEL_TYPE_ID(Type), sizeof(Type), &_cel_txc_val); \
    })
#endif

#define _CEL_STAGE_SET_DISPATCH(targetId, ...) \
    CEL_PP_CAT(_CEL_STAGE_SET_, CEL_PP_HAS_COMMA(__VA_ARGS__))(targetId, __VA_ARGS__)

#define cel_stage_set(targetId, ...) \
    _CEL_STAGE_SET_DISPATCH(targetId, __VA_ARGS__)

#define _CEL_STAGE_CUSTOM_0(opCode, targetId, Type) \
    CelSessionStageCustom( \
        CelSessionCurrent(), (uint32_t)(opCode), (uint64_t)(targetId), \
        CEL_TYPE_ID(Type), sizeof(Type), &_CelDefaults_##Type)

#define _CEL_STAGE_CUSTOM_DISPATCH(opCode, targetId, ...) \
    CEL_PP_CAT(_CEL_STAGE_CUSTOM_, CEL_PP_HAS_COMMA(__VA_ARGS__))(opCode, targetId, __VA_ARGS__)

#define cel_stage_custom(opCode, targetId, ...) \
    _CEL_STAGE_CUSTOM_DISPATCH(opCode, targetId, __VA_ARGS__)

#define cel_stage_remove(targetId, Type) \
    CelSessionStageRemove(CelSessionCurrent(), (uint64_t)(targetId), CEL_TYPE_ID(Type))

#define cel_stage_delete(targetId) \
    CelSessionStageDelete(CelSessionCurrent(), (uint64_t)(targetId))

#endif /* CELS_TRANSACTION_H */
