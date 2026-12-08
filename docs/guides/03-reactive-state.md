# 03. Reactive State Management

State management in CELS 1.0 combines **double-buffered reactive state cells** (`frontBuffer` / `backBuffer`) with **`CelData` defaults and reflection**, **positional State Hoisting (`cel_state`)**, and **pointer-validated leaf subscriptions (`Cel.State.watch(ptr)`)**.

---

## 1. The Double-Buffering Mental Model

Every reactive state cell allocated by `cel_state(T)` maintains two aligned buffers inside the session's nonmoving arena:

```
┌────────────────────────────────────────────────────────────────┐
│                       CelStateCell (T)                         │
│                                                                │
│  frontBuffer (Immutable Published Snapshot)                    │
│  [ count: 10, zoom: 1.0f, showGrid: true ]                     │
│    ▲                                                           │
│    │ Lock-free pointer read during evaluation                  │
│    │ Subscribed narrowly via Cel.State.watch(ptr)              │
│                                                                │
│  backBuffer (Staged Mutation Workspace)                        │
│  [ count: 15, zoom: 1.0f, showGrid: true ]                     │
│    ▲                                                           │
│    │ Staged writes inside cel_mutate(ptr) { this->... }        │
└────┼───────────────────────────────────────────────────────────┘
     │
     ▼ Pass boundary: memcmp(front, back) != 0 -> memcpy & queue watchers!
```

1. **Evaluation Phase (Reads)**: Composables read `const T *` pointers referencing `frontBuffer`, which never changes mid-pass.
2. **Mutation Phase (Writes)**: Signal handlers (`cel_connect`), broadcast subscribers (`cel_subscribe`), `CelTask` coroutines, and host callbacks stage edits into `backBuffer` via `cel_mutate(ptr)`.
3. **Publish Phase (`memcmp` Diff)**: At pass boundaries inside `Cel.Session.step`, CELS compares `frontBuffer` and `backBuffer` with `memcmp`. Only cells whose bytes actually changed are published and invalidate their subscribed watchers.

---

## 2. Declaring State Models with `CelData`

Declare every reactive state struct with `CelData`. In a single declaration, `CelData` generates:
1. `typedef struct Name { ... } Name;`
2. Authored default values (`_CelDefaults_Name`) used automatically by `cel_state(Name)` and `CelInit(Name, ...)`.
3. A `CelStructSchema` reflection table (`cel_schema(Name)`) enabling runtime inspection and automatic field migration.

```c
#include <cels/cels.h>

CelData(CameraHudState,
    (float,   yawDeg,    0.0f),
    (float,   pitchDeg, -15.0f),
    (float,   fovDeg,    60.0f),
    (int32_t, presetIdx, 0),
    (bool,    locked,    false)
);
```

> [!IMPORTANT]
> Order struct fields from widest alignment to narrowest (`64-bit` $\rightarrow$ `32-bit / float` $\rightarrow$ `16-bit` $\rightarrow$ `8-bit / bool`) so no uninitialized compiler padding holes exist inside byte-diffed state structs.

---

## 3. Idiomatic State Hoisting (`cel_state`, `Cel.State.watch`, `cel_mutate`)

State Hoisting eliminates global string keys, hash collisions, and full-tree re-renders:

### Step 1: Hoist State at the Lowest Common Owner (`cel_state`)

`cel_state(Type)` allocates a double-buffered cell pinned to the current slot, seeds it from `CelData` defaults (or named zero-preserving overrides), and returns the `frontBuffer` pointer **without** subscribing the owner:

```c
CelData(AdjustYawSignal, (float, deltaDeg, 0.0f));
CelData(ResetCameraSignal);

CelComposition(CameraWorkspace) {
    /* Seeded automatically: yawDeg=0, pitchDeg=-15, fovDeg=60, presetIdx=0, locked=false */
    CameraHudState *cam = cel_state(CameraHudState);

    cel_connect(AdjustYawSignal, sig) {
        cel_mutate(cam) {
            if (!this->locked) {
                this->yawDeg += sig->deltaDeg;
            }
        }
    }

    cel_connect(ResetCameraSignal) {
        cel_mutate(cam) {
            *this = CelInit(CameraHudState, .fovDeg = 60.0f);
        }
    }

    /* Pass pointer down to narrow child consumers: */
    CameraAngleReadout(cam);
    CameraLockBadge(cam);
}
```

You can also override specific initial fields at creation time while preserving explicit `0`, `0.0f`, and `false` overrides:

```c
CameraHudState *orthoCam = cel_state(CameraHudState, .pitchDeg = 0.0f, .locked = true);
```

### Step 2: Subscribe at the Narrowest Leaf (`Cel.State.watch(ptr)`)

Inside leaf composables that read `*cam`, call `Cel.State.watch(cam)`:

```c
CelComposable(CameraAngleReadout, const CameraHudState *, cam) {
    if (Cel.State.watch(cam) == NULL) {
        return;
    }

    const CelStr line = CelString.format(
        "Yaw: %.1f deg | Pitch: %.1f deg | FOV: %.0f",
        cam->yawDeg, cam->pitchDeg, cam->fovDeg
    );
    printf("%.*s\n", CEL_STR_FMT(line));
}
```

**Safety Guarantees of `Cel.State.watch(ptr)`**:
- Validates `ptr` against the active session's bounded `stateCells` registry—never dereferencing memory before arbitrary caller pointers.
- Returns `NULL` and records an actionable `CelError` diagnostic if called outside an active composable, passed an unverified stack/heap pointer, or if watcher capacity is exhausted (`NULL` input is a quiet no-op returning `NULL`).
- Subscribes **only** `CameraAngleReadout`, so mutating `cam` skips unrelated siblings under `CameraWorkspace` in $O(1)$.

### Step 3: Stage Mutations (`cel_mutate(ptr)`)

Inside `cel_mutate(ptr) { ... }`, `this` is a typed mutable pointer to the cell's `backBuffer`:

```c
cel_mutate(cam) {
    this->yawDeg   = 45.0f;
    this->presetIdx = 1;
}
```

- **Where `cel_mutate` Is Allowed**: Inside `cel_connect`, `cel_subscribe`, `CelTask` (`cel_run` / `cel_cancel`), `onAttach`, or host callbacks outside render evaluation.
- **Where `cel_mutate` Is Forbidden**: Unconditionally inside a `CelComposition` or `CelComposable` render body (enforced by runtime assertion).

---

## 4. Private Per-Node Slot Memory (`cel_remember`)

When a composable needs private persistent storage across frames that does *not* notify other composables (such as cached measurements, local counters, or opaque handles), use `cel_remember(Type, init[, onDestroy])`:

```c
static void DestroyScratchHandle(void *slotPtr, CelSession *session) {
    (void)session;
    uint32_t *id = (uint32_t *)slotPtr;
    if (id != NULL && *id != 0u) {
        *id = 0u;
    }
}

CelComposable(PerfCounterBadge) {
    uint32_t *evalCount = cel_remember(uint32_t, 0u);
    uint32_t *handleId  = cel_remember(uint32_t, 101u, DestroyScratchHandle);
    (*evalCount)++;
    (void)handleId;
}
```

---

## 5. Best Practices & Anti-Patterns

- **Never Cast Away `const` on `frontBuffer` Pointers**: Writing directly to `(CameraHudState *)cam` corrupts the published snapshot, bypasses `memcmp` dirty tracking, and drops reactive invalidations. Always stage changes through `cel_mutate(ptr)`.
- **Respect Actor Boundaries Across Sessions**: Each `CelSession` mutates only its own `cel_state` cells on its owning thread. Cross-session and background-thread updates publish messages via `cel_broadcast` and mutate locally inside `cel_subscribe`.
- **Keep 60+ FPS Continuous Simulation Out of UI `cel_state`**: Use `cel_state` for discrete structural and UI state changes, `cel_transition` for eased scalar presentation, and dedicated simulation loops/systems for per-frame physics transforms.

---

## Next Steps

- Proceed to [04. Resource Lifecycles](04-lifecycles.md) to pair native resource acquisition and LIFO teardown with `onAttach`, `onEnter`, `onExit`, `onDetach`, and `CelLifecycle`.
