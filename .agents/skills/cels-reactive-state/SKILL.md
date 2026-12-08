---
name: cels-reactive-state
description: Provide technical guidance on CELS 1.0 double-buffered reactive state, CelData schema defaults, state hoisting with cel_state, Cel.State.watch(ptr), cel_mutate(ptr), cel_remember slot storage, safe Zone-4 lifecycles (onAttach/onDetach), and in-memory state migration.
license: Apache-2.0
compatibility: ISO C99 (-std=c99), CMake 3.20+, GCC/Clang (including clang-cl)
metadata:
  author: CELS Authors
  version: "1.0.0"
  last-updated: '2026-12-08'
  category: state-management
  keywords:
    - reactive-state
    - state-hoisting
    - CelData
    - cel_state
    - Cel.State.watch
    - cel_mutate
    - cel_remember
    - CelLifecycle
    - onAttach
    - onDetach
    - state-migration
    - C99
---

# CELS 1.0 Reactive State, Slot Memory & Lifecycles Guide

CELS 1.0 pairs **double-buffered reactive state cells** with **`CelData` reflection** and **pointer-validated leaf subscriptions (`Cel.State.watch(ptr)`)**. State is allocated positionally in the slot table, hoisted down the call tree as ordinary C pointers, mutated exclusively in staged `cel_mutate(ptr)` blocks, and torn down in strict LIFO order on unmount.

---

## 1. Declaring State Contracts with `CelData`

Declare reactive state structs with `CelData` so every cell automatically inherits authored field defaults and a `CelStructSchema` (`cel_schema(T)`) for padding-safe initialization, inspection, and live field migration:

```c
#include <cels/cels.h>

CelData(InspectorState,
    (float,    zoom,        1.0f),
    (int32_t,  selectedTab, 0),
    (bool,     showGrid,    true),
    (bool,     showStats,   false)
);
```

> **Padding Discipline**: Order raw struct fields from widest alignment to narrowest (`64-bit` $\rightarrow$ `32-bit` $\rightarrow$ `16-bit` $\rightarrow$ `8-bit / bool`) and avoid uninitialized padding holes so `memcmp` dirty-checking between `frontBuffer` and `backBuffer` is 100% deterministic.

---

## 2. State Hoisting: `cel_state`, `Cel.State.watch(ptr)` & `cel_mutate(ptr)`

### Step 1: Allocate & Hoist (`cel_state`)

`cel_state(Type)` allocates a double-buffered cell pinned to the calling composable's slot, seeds both `frontBuffer` and `backBuffer` from `CelData` defaults (or named overrides), and returns the `frontBuffer` pointer **without** subscribing the owner:

```c
CelComposition(EditorWorkspace) {
    /* Seeded automatically from InspectorState's CelData defaults: */
    InspectorState *insp = cel_state(InspectorState);

    /* Or override specific initial fields (preserving explicit 0 / false): */
    InspectorState *alt  = cel_state(InspectorState, .zoom = 2.0f, .showGrid = false);
    (void)alt;

    cel_connect(ToggleGridSignal) {
        cel_mutate(insp) {
            this->showGrid = !this->showGrid;
        }
    }

    /* Hoist pointer down to narrow child consumers: */
    ToolbarStrip(insp);
    ViewportOverlay(insp);
}
```

### Step 2: Narrow Leaf Subscription (`Cel.State.watch(ptr)`)

Call `Cel.State.watch(ptr)` inside the narrowest child composable that reads `*ptr`. The runtime validates `ptr` against active `frontBuffer` cells in the current session (never dereferencing arbitrary memory before `ptr`) and subscribes **only** the calling composable group:

```c
CelComposable(ViewportOverlay, const InspectorState *, insp) {
    if (Cel.State.watch(insp) == NULL) {
        return; /* NULL input or invalid context safely rejected with CelError diagnostic */
    }

    if (insp->showGrid) {
        cel_key(CEL_ID("Overlay_Grid")) { GridLines(insp->zoom); }
    }
}
```

- **Single Canonical Spelling**: `Cel.State.watch(ptr)` (lowercase `watch`) is the sole reactive subscription API. Embedding frameworks that define `CELS_NO_SERVICE_DSL` forward to `CelsApiV1()->State.watch(ptr)`.

### Step 3: Staged Double-Buffered Mutation (`cel_mutate(ptr)`)

`cel_mutate(ptr)` resolves the cell's staging `backBuffer` as a typed `this` pointer:

```c
cel_mutate(insp) {
    this->selectedTab = 2;
    this->zoom        = 1.5f;
}
```

- **Allowed Scopes**: Inside `cel_connect`, `cel_subscribe`, `CelTask` (`cel_run` / `cel_cancel`), `onAttach`, or host callbacks outside active render evaluation.
- **Forbidden Scope**: Never call `cel_mutate` unconditionally inside a `CelComposition` or `CelComposable` render body (`assert(!isRecomposing || isExecutingTask || eventHandlerDepth > 0)`).
- **`memcmp` Dirty Filtering**: At publish boundaries, CELS compares `frontBuffer` and `backBuffer` with `memcmp`; identical writes do not trigger redundant recompositions.

---

## 3. Component-Local Slot Memory (`cel_remember`)

For private per-composable state that persists across frames without reactive observers (cached layout metrics, render counters, native resource IDs), use `cel_remember`:

```c
static void ReleaseBufferHandle(void *slotPtr, CelSession *session) {
    (void)session;
    uint32_t *handle = (uint32_t *)slotPtr;
    if (handle != NULL && *handle != 0u) {
        /* Release external handle */
        *handle = 0u;
    }
}

CelComposable(WaveformPreview) {
    uint32_t *passCount = cel_remember(uint32_t, 0u);
    uint32_t *gpuBuf    = cel_remember(uint32_t, 42u, ReleaseBufferHandle);
    (*passCount)++;
    (void)gpuBuf;
}
```

Pointers returned by `cel_remember` and `cel_state` reside in the session's nonmoving `dataArena` and remain address-stable across sibling reorderings and tree mutations until the owning composable unmounts.

---

## 4. Resource Lifecycles (`onAttach`, `onEnter`, `onExit`, `onDetach` & `CelLifecycle`)

CELS provides four Zone-4 lifecycle clauses valid directly inside `CelComposable`, `CelComposition`, or reusable `CelLifecycle` definitions:

| Clause | When Executed | Ordering |
| :--- | :--- | :--- |
| `onAttach { ... }` | Exactly once when the group first mounts into the slot table | Top-down mount order |
| `onEnter { ... }` | Every time the group's body evaluates (including initial mount) | Pre-order entry |
| `onExit(childCount) { ... }` | Immediately after the group's body finishes evaluating (`childCount` = direct children) | Post-order exit |
| `onDetach { ... }` | Exactly once when the group is pruned from the tree or the session drops | **Strict LIFO (child before parent)** |

### Inline Composable Lifecycle vs. Reusable `CelLifecycle`

```c
/* 1. Inline clauses directly inside a CelComposable: */
CelComposable(AudioChannelStrip, uint32_t, busId) {
    onAttach { /* Acquire bus voice once */ }
    onExit(children) { (void)children; /* Post-children layout/commit */ }
    onDetach { /* Guaranteed LIFO release when pruned */ }
    (void)busId;
}

/* 2. Reusable parameterized CelLifecycle controller: */
CelLifecycle(SocketLifecycle, int32_t, fd) {
    onAttach { (void)fd; /* Configure non-blocking socket */ }
    onDetach { (void)fd; /* Close socket deterministically */ }
}

CelComposable(TelemetryClient, int32_t, socketFd) {
    cel_lifecycle(SocketLifecycle, socketFd);
}
```

---

## 5. In-Memory State Introspection, Hydration & Schema Migration

`Cel.Session` exposes four pure in-memory APIs for devtools, save/restore snapshots, and external hot-reload hosts:

- **`Cel.Session.visitStates(&session, visitorFn, userData)`**: Iterates all active state cells, exposing `const CelStateView *` (`cellId`, `pathKey`, `typeId`, `schemaHash`, `size`, `schema`, read-only `data`, `flags`).
- **`Cel.Session.hydrateState(&session, pathKey, typeId, CelBytes(ptr, len))`**: Validates type, size, non-pointer safety, and `CelSchema` constraints before staging bytes into `backBuffer` and invalidating watchers.
- **`Cel.Session.invalidateAll(&session)`**: Re-evaluates all mounted groups non-destructively while preserving state cells.
- **`Cel.Session.setMigrateHook(&session, migrateFn, userData)`**: Optional semantic upgrade callback invoked after automatic `CelSchema` field-by-field migration when a `CelData` state struct changes layout across an external reload.
