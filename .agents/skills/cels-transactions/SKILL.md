---
name: cels-transactions
description: Provide technical guidance on CELS 1.0 lock-free double-buffered CelTransactionBatch staging, declarative cel_has component reconciliation, cel_stage_* directives, and atomic or cross-thread backend commit pipelines.
license: Apache-2.0
compatibility: ISO C99 (-std=c99), CMake 3.20+, GCC/Clang (including clang-cl)
metadata:
  author: CELS Authors
  version: "1.0.0"
  last-updated: '2026-12-08'
  category: transactions-and-staging
  keywords:
    - transactions
    - CelTransactionBatch
    - cel_has
    - cel_stage_set
    - cel_stage_remove
    - cel_stage_delete
    - cel_stage_custom
    - double-buffering
    - backend-bridge
    - C99
---

# CELS 1.0 Transactions & Backend Staging Guide

CELS 1.0 includes a **zero-allocation, double-buffered transaction staging pipeline (`CelTransactionBatch`)** so declarative trees can drive external renderers, terminal buffers, ECS worlds, or audio queues without taking locks or mutating external backends mid-recomposition.

```
[ CelComposition / CelComposable / CelTask ]
       │
       ├── cel_has(Transform2D, .x = 12.0f, .y = 8.0f)   (Declarative diff on group exit)
       ├── cel_stage_set(entityId, Health, .hp = 100)    (Explicit CEL_OP_SET)
       ├── cel_stage_remove(entityId, ShieldTag)         (Explicit CEL_OP_REMOVE)
       └── cel_stage_delete(entityId)                    (Explicit CEL_OP_DELETE)
       │
       ▼
[ session->transactionBatches[activeBatchIndex] ]        (Contiguous ops[] + data[] arena)
       │
       ├── Single-Thread Host: Cel.Session.commitTransactions(&session, handler, ctx)
       └── Cross-Thread Worker: Cel.Session.swapTransactionBatches(&session)
                                 └─► Cel.Session.readyBatch(&session)
                                 └─► Cel.Session.clearReadyBatch(&session)
```

---

## 1. Declarative Component Reconciliation (`cel_has`)

Declare component payloads with `CelData`. Inside any active composable group, `cel_has(Type[, .field = val, ...])` declares that the current group owns component `Type` for this evaluation pass:

- When first declared (or when its bytes change), CELS stages **`CEL_OP_SET`** into the active `CelTransactionBatch`.
- If a subsequent recomposition of that group **omits** `cel_has(Type, ...)`, `CelSessionExitGroup` automatically detects the missing component and stages **`CEL_OP_REMOVE`**!
- When the group itself unmounts, cleanup hooks stage **`CEL_OP_DELETE`**.

```c
#include <cels/cels.h>

CelData(BadgeStyle,
    (uint32_t, colorHex, 0x3B82F6u),
    (bool,     pulsing,  false)
);
CelData(PinnedTag);

CelComposable(AlertNode, bool, isPinned, uint32_t, color) {
    cel_has(BadgeStyle, .colorHex = color, .pulsing = true);

    if (isPinned) {
        /* Automatically stages CEL_OP_SET when true, and CEL_OP_REMOVE when flipped false! */
        cel_has(PinnedTag);
    }
}
```

---

## 2. Explicit Transaction Staging Macros (`cel_stage_*`)

When targeting an explicit external `uint64_t targetId` (such as an entity handle, draw-list slot, or audio channel) from a `CelComposable`, `onAttach`/`onDetach` clause, or `CelTask`:

| Directive | Staged `CelOpCode` | Usage |
| :--- | :---: | :--- |
| `cel_stage_set(targetId, Type[, .f = v, ...])` | `CEL_OP_SET` | Copies `CelInit(Type, ...)` payload into the active batch linear arena. |
| `cel_stage_remove(targetId, Type)` | `CEL_OP_REMOVE` | Stages removal of `CEL_TYPE_ID(Type)` from `targetId`. |
| `cel_stage_delete(targetId)` | `CEL_OP_DELETE` | Stages destruction of `targetId` (ideal inside `onDetach`). |
| `cel_stage_custom(opCode, targetId, Type[, ...])` | `opCode` (`>= CEL_OP_CUSTOM`) | Stages a domain-defined command opcode + typed payload. |

```c
#define CMD_PLAY_SFX (CEL_OP_CUSTOM + 1u)

CelData(Position2D, (float, x, 0.0f), (float, y, 0.0f));
CelData(SfxCommand, (uint32_t, clipId, 0u), (float, gain, 1.0f));

CelComposable(EnemyActor, uint64_t, actorId, float, x, float, y) {
    onAttach {
        (void)cel_stage_custom(CMD_PLAY_SFX, actorId, SfxCommand, .clipId = 7u, .gain = 0.8f);
    }
    onDetach {
        (void)cel_stage_delete(actorId);
    }

    (void)cel_stage_set(actorId, Position2D, .x = x, .y = y);
}
```

---

## 3. Committing & Draining Transaction Batches

### Pattern A: Single-Thread Atomic Commit (`commitTransactions`)

After `Cel.Session.step(&session, dtMs)` converges, drain all staged operations in exact tree-walk order via a `CelTransactionHandler`:

```c
static void ApplyBackendOp(
    CelOpCode   opCode,
    uint64_t    targetId,
    uint64_t    typeKey,
    const void *data,
    size_t      size,
    void       *userData)
{
    BackendWorld *world = (BackendWorld *)userData;
    switch (opCode) {
        case CEL_OP_SET:    BackendSetComponent(world, targetId, typeKey, data, size); break;
        case CEL_OP_REMOVE: BackendRemoveComponent(world, targetId, typeKey);          break;
        case CEL_OP_DELETE: BackendDeleteEntity(world, targetId);                      break;
        default:            BackendCustomCommand(world, opCode, targetId, data, size); break;
    }
}

void StepAndCommitFrame(CelSession *session, BackendWorld *world, float dtMs) {
    if (Cel.Session.step(session, dtMs) == CEL_OK) {
        (void)Cel.Session.commitTransactions(session, ApplyBackendOp, world);
    }
}
```

### Pattern B: Lock-Free Cross-Thread Double-Buffering (`swapTransactionBatches`)

Each `CelSession` pre-carves **two** `CelTransactionBatch` buffers (`transactionBatches[2]`) inside its `CelMem` arena. While the session thread writes into `activeBatchIndex`, a render or simulation worker thread can consume `1 - activeBatchIndex` without lock contention:

```c
/* 1. Session thread at frame boundary: */
Cel.Session.swapTransactionBatches(&session);

/* 2. Worker / render thread consumes the swapped ready batch: */
const CelTransactionBatch *ready = Cel.Session.readyBatch(&session);
if (ready != NULL) {
    for (uint32_t i = 0u; i < ready->opCount; ++i) {
        const CelTransactionOp *op = &ready->ops[i];
        const void *payload = (op->size > 0u) ? (ready->data + op->dataOffset) : NULL;
        ApplyBackendOp((CelOpCode)op->opCode, op->targetId, op->typeKey, payload, op->size, world);
    }
    Cel.Session.clearReadyBatch(&session);
}
```

---

## 4. Invariants & Anti-Patterns

1. **Never Mutate External Worlds Directly Mid-Walk**: Calling external renderer or ECS mutation APIs directly inside a `CelComposable` body causes partial-frame state if a later sibling triggers a multi-pass `cel_signal` convergence retry. Stage operations into `CelTransactionBatch` and commit once after `step` converges.
2. **Never Commit Inside a Composable Body**: Only the host loop (or a registered post-step callback) calls `Cel.Session.commitTransactions` or `Cel.Session.swapTransactionBatches`.
3. **Pass Host Subsystems via `CelProvider` or Session `userData`**: Use `CelProvider` / `cel_context(T)` for typed subtree configuration and `Cel.Session.setUserData(&session, world)` for host commit callbacks.
