/** @file transaction_batch.c
 * @brief Lockless double-buffered CelTransactionBatch staging (SET / REMOVE /
 *        DELETE / CUSTOM), batch swapping, and synchronous handler commit.
 */
#define CELS_NO_KWARGS 1
#include "../session/session_internal.h"

static bool _CelStageTransactionOp(
    CelSession *session,
    uint32_t    opCode,
    uint64_t    targetId,
    uint64_t    typeKey,
    size_t      size,
    const void *data)
{
    if (session == NULL) {
        session = CelSessionCurrent();
    }
    if (session == NULL || session->magic != CEL_SESSION_MAGIC) {
        (void)CelError.report(
            CEL_ERR_STATE, "cels.transaction", cel_source_here(),
            "Transaction staging requires an active or initialized CelSession");
        return false;
    }
    if (size > 0u && data == NULL) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.transaction", cel_source_here(),
            "Transaction payload pointer cannot be NULL when size (%zu) > 0", size);
        return false;
    }

    CelTransactionBatch *const batch =
        &session->transactionBatches[session->activeBatchIndex & 1u];

    if (batch->opCount >= batch->opCapacity) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.transaction", cel_source_here(),
            "Transaction op buffer capacity (%u) exhausted", batch->opCapacity);
        return false;
    }

    /* 16-byte align each payload inside batch->data for UBSan-clean struct reads */
    const uint32_t alignedOffset = (batch->dataSize + 15u) & ~15u;
    if (size > 0u && ((size_t)alignedOffset + size > (size_t)batch->dataCapacity)) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.transaction", cel_source_here(),
            "Transaction payload buffer capacity (%u B) exhausted requesting %zu B",
            batch->dataCapacity, size);
        return false;
    }

    uint32_t storedOffset = 0u;
    if (size > 0u) {
        memcpy(&batch->data[alignedOffset], data, size);
        storedOffset    = alignedOffset;
        batch->dataSize = alignedOffset + (uint32_t)size;
    }

    batch->ops[batch->opCount++] = (CelTransactionOp){
        targetId,
        typeKey,
        opCode,
        (uint32_t)size,
        storedOffset,
        0u
    };
    return true;
}

bool CelSessionStageSet(
    CelSession *session,
    uint64_t    targetId,
    uint64_t    typeKey,
    size_t      size,
    const void *data)
{
    if (targetId == 0u || typeKey == 0u) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.transaction", cel_source_here(),
            "cel_stage_set requires non-zero targetId and typeKey");
        return false;
    }
    return _CelStageTransactionOp(
        session, (uint32_t)CEL_OP_SET, targetId, typeKey, size, data);
}

bool CelSessionStageRemove(
    CelSession *session,
    uint64_t    targetId,
    uint64_t    typeKey)
{
    if (targetId == 0u || typeKey == 0u) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.transaction", cel_source_here(),
            "cel_stage_remove requires non-zero targetId and typeKey");
        return false;
    }
    return _CelStageTransactionOp(
        session, (uint32_t)CEL_OP_REMOVE, targetId, typeKey, 0u, NULL);
}

bool CelSessionStageDelete(CelSession *session, uint64_t targetId) {
    if (targetId == 0u) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.transaction", cel_source_here(),
            "cel_stage_delete requires a non-zero targetId");
        return false;
    }
    return _CelStageTransactionOp(
        session, (uint32_t)CEL_OP_DELETE, targetId, 0u, 0u, NULL);
}

bool CelSessionStageCustom(
    CelSession *session,
    uint32_t    opCode,
    uint64_t    targetId,
    uint64_t    typeKey,
    size_t      size,
    const void *data)
{
    return _CelStageTransactionOp(session, opCode, targetId, typeKey, size, data);
}

uint32_t _CelSessionCommitTransactions(
    CelSession           *session,
    CelTransactionHandler handler,
    void                 *userData)
{
    if (session == NULL || session->magic != CEL_SESSION_MAGIC) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.transaction", cel_source_here(),
            "Cel.Session.commitTransactions requires an initialized CelSession");
        return 0u;
    }

    CelTransactionBatch *const batch =
        &session->transactionBatches[session->activeBatchIndex & 1u];
    const uint32_t committed = batch->opCount;

    if (handler != NULL) {
        for (uint32_t i = 0u; i < committed; ++i) {
            const CelTransactionOp *const op = &batch->ops[i];
            const void *const payload =
                (op->size > 0u) ? (const void *)&batch->data[op->dataOffset] : NULL;
            handler(
                (CelOpCode)op->opCode,
                op->targetId,
                op->typeKey,
                payload,
                (size_t)op->size,
                userData);
        }
    }

    batch->opCount  = 0u;
    batch->dataSize = 0u;
    return committed;
}

void _CelSessionSwapTransactionBatches(CelSession *session) {
    if (session == NULL || session->magic != CEL_SESSION_MAGIC) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.transaction", cel_source_here(),
            "Cel.Session.swapTransactionBatches requires an initialized CelSession");
        return;
    }
    session->activeBatchIndex ^= 1u;
    CelTransactionBatch *const nextActive =
        &session->transactionBatches[session->activeBatchIndex & 1u];
    nextActive->opCount  = 0u;
    nextActive->dataSize = 0u;
}

const CelTransactionBatch *_CelSessionReadyBatch(const CelSession *session) {
    if (session == NULL || session->magic != CEL_SESSION_MAGIC) {
        return NULL;
    }
    return &session->transactionBatches[(session->activeBatchIndex ^ 1u) & 1u];
}

void _CelSessionClearReadyBatch(CelSession *session) {
    if (session == NULL || session->magic != CEL_SESSION_MAGIC) {
        return;
    }
    CelTransactionBatch *const ready =
        &session->transactionBatches[(session->activeBatchIndex ^ 1u) & 1u];
    ready->opCount  = 0u;
    ready->dataSize = 0u;
}
