# CELS Architecture: Double-Buffered State, Schema Migration & Transactions

## 1. Executive Summary

Shared mutable state updated mid-render causes torn reads, order-dependent UI inconsistencies, and thread-safety hazards. CELS 1.0 enforces a **double-buffered reactive state and transaction architecture**:

1. **`frontBuffer` (Immutable Published Snapshot)**: Read locklessly during tree evaluation via ordinary `const T *` C pointers validated by `Cel.State.watch(ptr)`. Never modified mid-pass.
2. **`backBuffer` (Mutable Staging Workspace)**: Written exclusively inside `cel_mutate(ptr) { this->field = ...; }` blocks (or `Cel.Session.hydrateState`).
3. **`memcmp`-Gated Atomic Publish**: At pass boundaries inside `Cel.Session.step`, `CelStatePublishDirty` compares `frontBuffer` and `backBuffer` with `memcmp`, copying bytes and enqueuing subscribed `watcherKeys` *only* when effective bytes actually changed.
4. **First-Class `CelStructSchema` Reflection & Migration**: Every `cel_state(T)` cell declared with `CelData` carries `(pathKey, typeId, schemaHash, size, schema)`, powering public state snapshots (`visitStates`), validated hydration (`hydrateState`), and automatic field-by-field migration across external code reloads.

```
+---------------------------------------------------------------------------------------------------+
|                                   SESSION STEP EXECUTION TIMELINE                                 |
+---------------------------------------------------------------------------------------------------+
|  1. Event / Signal / Task       2. Pass-Boundary Publish          3. Tree Evaluation Walk         |
|                                                                                                   |
|  cel_mutate(ptr) {              if (memcmp(front, back) != 0)     Cel.State.watch(ptr)            |
|      this->count += 1;   ===>       memcpy(front, back, size); => Reads immutable frontBuffer     |
|  }  (Writes backBuffer)             Enqueue watcherKeys[]         (Zero locks, zero torn reads)   |
+---------------------------------------------------------------------------------------------------+
```

---

## 2. Memory Geometry: 32-Byte `CelStateHeader` & `CelStateCell`

### 2.1 `CelStateCell` Registry Entry

Each `CelSession` carves `stateCells[maxStates]` from its 64B-aligned `CelMem` arena:

```c
typedef struct CelStateCell {
    uint64_t               cellId;                      /* Stable cell slot identity            */
    uint64_t               pathKey;                     /* Deterministic ancestor + ordinal key */
    uint64_t               typeId;                      /* 64-bit FNV-1a nominal type hash      */
    uint64_t               schemaHash;                  /* 64-bit structural field-layout hash  */
    const CelStructSchema *schema;                      /* Reflected CelData schema (or NULL)   */
    void                  *frontBuffer;                 /* Published read-only snapshot         */
    void                  *backBuffer;                  /* Staged mutable workspace             */
    uint64_t               watcherKeys[CEL_MAX_WATCHERS];
    uint32_t               size;                        /* Payload size in bytes                */
    uint32_t               flags;                       /* CelStateFlags bitmask                */
    uint16_t               watcherCount;
    uint8_t                isDirty;
    uint8_t                inUse;
    uint32_t               _pad0;
} CelStateCell;
```

### 2.2 32-Byte `CelStateHeader` Alignment Invariant

When a cell allocates its `frontBuffer` from the session's 64-byte-aligned `dataArena`, it reserves `sizeof(CelStateHeader) + size` bytes so a 32-byte header immediately precedes the user pointer:

```c
#define CEL_STATE_MAGIC 0x43454C53u /* 'CELS' */

typedef struct CelStateHeader {
    struct CelSession *session;   /* Offset  0 (8 B): Owning session pointer     */
    uint64_t           pathKey;   /* Offset  8 (8 B): Structural path identity   */
    uint32_t           magic;     /* Offset 16 (4 B): CEL_STATE_MAGIC while live */
    uint32_t           size;      /* Offset 20 (4 B): Exact payload byte size    */
    uint64_t           _reserved; /* Offset 24 (8 B): Explicit padding -> 32 B   */
} CelStateHeader;

CEL_STATIC_ASSERT(sizeof(CelStateHeader) == 32u, cel_state_header_32_bytes);
```

```
64B-Aligned Allocation:
Byte:  0                   8                  16        20        24                  32
      +-------------------+-------------------+---------+---------+-------------------+===================+
      |      session      |      pathKey      |  magic  |  size   |     _reserved     |  frontBuffer (T)  |
      +-------------------+-------------------+---------+---------+-------------------+===================+
      |<------------------------ CelStateHeader (32 bytes) -------------------------->|<-- 32B-Aligned -->|
```

Because `sizeof(CelStateHeader) == 32`, `frontRaw + 32` is guaranteed **32-byte (and 16-byte SIMD) aligned**, and accessing the header pulls the first 32 bytes of `frontBuffer` into the very same 64-byte L1 cache line.

---

## 3. Pointer-Validated Subscriptions (`Cel.State.watch`)

`cel_state(T)` seeds new cells from `_CelDefaults_T` (or `CelInit(T, ...)` overrides) and returns `frontBuffer` **without** subscribing the declaring parent composable. Child composables subscribe narrowly via `Cel.State.watch(ptr)`:

1. **Bounded Registry Validation (Never Dereferences Arbitrary Pointers)**:
   `Cel.State.watch(ptr)` verifies that an active `CelSession` is currently evaluating a group on the calling thread and checks the session's bounded `stateCells` registry for `cell->inUse && cell->frontBuffer == ptr`. It **never** reads `ptr - 32` on unverified caller memory—foreign stack/heap pointers or stale unmounted pointers are rejected safely, recording a `CelError` diagnostic and returning `NULL`.
2. **Idempotent Narrow Registration**:
   Appends the active group's `key` to `cell->watcherKeys` (deduplicating repeated watches within the same group) and returns `cell->frontBuffer` as `const void *`.
3. **Embedding Service ABI (`CELS_NO_SERVICE_DSL`)**:
   Higher-level frameworks that extend the `Cel.` namespace define `CELS_NO_SERVICE_DSL` before `#include <cels/cels.h>` and forward `State.watch` directly to `CelsApiV1()->State.watch`.

---

## 4. Staged Mutation & Render-Purity Enforcement (`cel_mutate`)

`cel_mutate(ptr)` resolves the owning cell and binds a typed `this` pointer to `cell->backBuffer` (in C++20 bridges, `cels::mutate(ptr, [&](T &next) { ... })` provides the equivalent lambda interface without C++ `this` keyword collision).

### 4.1 Pure Render Guard

Calling `cel_mutate` unconditionally during render evaluation would violate referential transparency. `CelStateMutateInstance` enforces:

```c
assert((!session->isRecomposing || session->isExecutingTask || session->eventHandlerDepth > 0u) &&
       "cel_mutate is only valid inside event/signal/broadcast handlers, CelTask, or host callbacks.");
```

### 4.2 Padding Safety & `memcmp` Dirty Publish

First-time mutations within a frame copy `frontBuffer` into `backBuffer` before applying the user's `cel_mutate` block so untouched fields retain their latest committed values. At publish time:
- If `memcmp(cell->frontBuffer, cell->backBuffer, cell->size) == 0`, `isDirty` clears with **zero invalidations** queued.
- If bytes differ, `memcpy(cell->frontBuffer, cell->backBuffer, cell->size)` publishes the snapshot atomically and queues all `watcherKeys` for recomposition.

---

## 5. In-Memory Introspection, Hydration & `CelSchema` Migration

CELS 1.0 embeds zero OS `.dll` / `.so` loader code, exposing instead four pure in-memory state primitives on `Cel.Session`:

1. **`Cel.Session.visitStates(&session, visitorFn, userData)`**:
   Walks active cells in deterministic mount order, yielding `CelStateView` (`cellId`, `pathKey`, `typeId`, `schemaHash`, `size`, `schema`, `data`, `flags`) for inspectors, LiveSync, or pre-reload snapshots.
2. **`Cel.Session.hydrateState(&session, pathKey, typeId, CelBytes(data, len))`**:
   Rejects mid-render calls (`CEL_ERR_INVALID_STATE`), verifies `typeId` and `size`, blocks raw byte injection into pointer-bearing structs (`CEL_STATE_FLAG_HAS_POINTERS` $\rightarrow$ `CEL_ERR_UNSUPPORTED`), runs `CelSchema.validateValue` when a schema is attached, stages bytes into **`backBuffer`**, and enqueues watchers.
3. **Automatic `CelSchema` Field Migration on Layout Change**:
   When a `CelData`-backed `cel_state(T)` struct adds, removes, or reorders fields across an external code reload (`oldTypeId == newTypeId`, `oldSchemaHash != newSchemaHash`):
   - CELS allocates fresh buffers seeded from the new `_CelDefaults_T`.
   - Copies every matching non-pointer field by `(stableName, kind, size, count)` using `CelSchema.migrateFields` (skipping pointer/slice fields so unloaded `.rodata` pointers never dangle).
   - Invokes any custom `CelStateMigrateFn` installed via `Cel.Session.setMigrateHook(&session, hook, userData)`.
   - Zeroes `oldHeader->magic = 0u` so stale pre-resize pointers fail cleanly while preserving `watcherKeys`.

---

## 6. Lock-Free Double-Buffered `CelTransactionBatch`

External backends (renderers, terminal buffers, ECS worlds) consume structural mutations through two pre-carved `CelTransactionBatch` arenas (`session->transactionBatches[2]`):

1. **Staging**: `cel_has` and `cel_stage_{set,remove,delete,custom}` append `CelTransactionOp` descriptors and contiguous payload bytes into `transactionBatches[activeBatchIndex]` with zero locks.
2. **Handoff**: At frame end, the host either drains synchronously via `Cel.Session.commitTransactions(&session, handler, userData)` or flips `activeBatchIndex ^= 1u` via `Cel.Session.swapTransactionBatches(&session)` so a worker thread can drain `Cel.Session.readyBatch(&session)` concurrently without stalling the next composition step.
