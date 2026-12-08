---
name: cels-time-and-motion
description: Provide technical guidance on deterministic dtMs stepping, declarative scalar transitions (cel_transition), pure-C99 easing curves, and stackful cooperative coroutines (CelTask, cel_run, cel_cancel, cel_wait, cel_yield, cel_await) in CELS 1.0.
license: Apache-2.0
compatibility: ISO C99 (-std=c99), CMake 3.20+, GCC/Clang (including clang-cl)
metadata:
  author: CELS Authors
  version: "1.0.0"
  last-updated: '2026-12-08'
  category: time-and-motion
  keywords:
    - time
    - motion
    - cel_transition
    - CelTask
    - cel_task
    - cel_run
    - cel_cancel
    - cel_wait
    - cel_yield
    - cel_await
    - easing
    - deterministic-dt
    - C99
---

# CELS 1.0 Time & Motion Guide: Deterministic `cel_transition` & `CelTask`

CELS 1.0 drives all temporal convergence and coroutine timers from explicit **`dtMs` frame steps** (`Cel.Session.step(&session, dtMs)` / `Cel.Engine.step(&engine, dtMs)`), eliminating mid-frame OS clock syscalls and making animations and async tests 100% deterministic.

Time and motion split cleanly into two complementary tools:
1. **Declarative Transitions (`cel_transition`)**: Continuous easing of visual scalars toward authoritative `CelData` state with $C^0$-continuous mid-flight retargeting and 0% CPU idle when settled.
2. **Cooperative Coroutines (`CelTask`)**: Stackful, lifecycle-bound procedural workflows supporting `cel_wait(ms)`, `cel_yield()`, `cel_await(Type, &out[, timeoutMs])`, and automatic `cel_cancel` teardown on unmount.

---

## 1. Decision Matrix: Transitions vs. Tasks

| Scenario | Tool | Rationale |
| :--- | :--- | :--- |
| Smooth health gauge, drawer slide, opacity fade | `cel_transition` | Interpolates toward authoritative target; retargets smoothly mid-flight; idles at 0% CPU when converged. |
| Multi-step handshake, retry backoff, timed sequence | `CelTask` | Preserves full C call stack across `cel_wait` / `cel_await` and cleans up automatically in `cel_cancel` on unmount. |
| Sequenced cutscene or toast notification banner | **Both** | `CelTask` advances discrete phase state over time; `cel_transition` eases visual coordinates and opacity. |
| High-frequency 60–240 FPS simulation of 10,000+ entities | External ECS | Continuous per-frame world transforms belong in contiguous simulation arrays, not UI `cel_state` invalidation. |

---

## 2. Declarative Transitions (`cel_transition`)

Keep application and gameplay state discrete and authoritative; ease only the visual projection inside the leaf `CelComposable`:

```c
#include <cels/cels.h>

CelData(GaugeState,
    (float, currentHp, 100.0f),
    (float, maxHp,     100.0f)
);

CelComposable(HealthGauge, const GaugeState *, gauge) {
    if (Cel.State.watch(gauge) == NULL) { return; }

    /* Named kwargs: .durationMs defaults to 200u, .curve defaults to CEL_EASE_OUT_QUAD */
    const float visualHp = cel_transition(gauge->currentHp,
        .durationMs = 400u,
        .curve      = CEL_EASE_OUT_CUBIC
    );

    const float ratio = (gauge->maxHp > 0.0f) ? (visualHp / gauge->maxHp) : 0.0f;
    (void)ratio;
}
```

### Key Guarantees
1. **Slot-Pinned, Zero `malloc`**: `CelTransitionState` lives inside the composable's nonmoving `dataArena` slot.
2. **Mid-Flight Retargeting**: If `gauge->currentHp` changes from `100 -> 40` and then to `10` at $t = 150\text{ ms}$, `cel_transition` captures the current interpolated position as the new `startVal` and eases smoothly toward `10` with zero visual pop.
3. **Zero-Idle Convergence**: While interpolating, `cel_transition` re-queues its owning group for the next `step`. The frame it reaches `targetVal`, invalidation stops (`Cel.Session.needsStep(&session) == false`).
4. **12 Pure-C99 Easing Curves (Zero `-lm`)**:
   - `CEL_EASE_LINEAR`
   - `CEL_EASE_IN_QUAD`, `CEL_EASE_OUT_QUAD`, `CEL_EASE_IN_OUT_QUAD`
   - `CEL_EASE_IN_CUBIC`, `CEL_EASE_OUT_CUBIC`, `CEL_EASE_IN_OUT_CUBIC`
   - `CEL_EASE_IN_SINE`, `CEL_EASE_OUT_SINE`, `CEL_EASE_IN_OUT_SINE` *(7th-order minimax polynomial — no `<math.h>` link dependency)*
   - `CEL_EASE_OUT_BACK`, `CEL_EASE_OUT_BOUNCE`
   - Custom curves: any function matching `float (*CelEasingFn)(float t)`.

---

## 3. Stackful Cooperative Coroutines (`CelTask`)

When `CELS_ENABLE_TASKS=ON` (default), `CelTask` defines a stack-preserving fiber coroutine accepting `0..4` typed parameters, with an optional `cel_cancel { ... }` cleanup block and a `cel_run { ... }` coroutine body:

```c
CelData(SyncState,
    (uint32_t, bytesSynced, 0u),
    (bool,     active,      false),
    (bool,     aborted,     false)
);

CelData(AckBroadcast, (uint32_t, chunkBytes, 0u));

CelTask(SyncSessionTask, SyncState *, sync, CelStr, endpoint) {
    cel_cancel {
        /* Guaranteed to run if parent composable unmounts or cel_task_cancel() is called */
        cel_mutate(sync) {
            this->active  = false;
            this->aborted = true;
        }
    }

    cel_run {
        (void)endpoint;
        cel_wait(200u); /* Non-blocking 200 ms suspension driven by session dtMs */

        AckBroadcast ack = {0};
        if (!cel_await(AckBroadcast, &ack, 500u)) {
            cel_task_cancel(); /* Jumps cleanly to cel_cancel and terminates fiber */
        }

        cel_mutate(sync) {
            this->bytesSynced += ack.chunkBytes;
            this->active       = false;
        }
    }
}
```

### Mounting & Querying a Task (`cel_task`)

Mount a task declaratively inside any `CelComposition` or `CelComposable`. Wrap conditional task mounts in `cel_key(...)` so toggling the condition prunes the task group and runs `cel_cancel` deterministically:

```c
CelComposable(SyncController, SyncState *, sync) {
    if (Cel.State.watch(sync) == NULL) { return; }

    if (sync->active) {
        cel_key(CEL_ID("Sync_ActiveTask")) {
            const CelTaskStatus status = cel_task(SyncSessionTask, sync, CelStr("127.0.0.1:9000"));
            (void)status; /* Inspect status.isRunning, status.isDone, status.isCancelled */
        }
    }
}
```

### Task Operators Inside `cel_run` (Including Nested Helper Functions!)

Because CELS tracks the active task fiber in thread-local storage during `CelTaskStep`, all suspension operators work both directly inside `cel_run` and inside C99 helper subroutines called from `cel_run`:

| Operator | Behavior |
| :--- | :--- |
| `cel_wait(ms)` | Suspends fiber until the session's `elapsedClockMs` advances by `ms` milliseconds. |
| `cel_yield()` | Suspends fiber for the current pass and resumes on the next `step`. |
| `cel_await(Type, &out)` | Suspends fiber until a `Type` signal or broadcast arrives on the session. |
| `cel_await(Type, &out, timeoutMs)` | Suspends fiber until `Type` arrives (`true`) or `timeoutMs` elapses (`false`). |
| `cel_task_cancel()` | Aborts the active task from any call depth, runs `cel_cancel { ... }`, and frees the fiber. |

---

## 4. Critical Rules & Pitfalls

1. **Never Call Blocking OS Sleeps**: Never invoke OS `sleep` / `usleep` inside `cel_run`—doing so freezes the entire session thread. Always suspend cooperatively with `cel_wait(ms)`.
2. **Never Base Business Rules on `cel_transition` Values**: Check authoritative `CelData` fields (`gauge->currentHp <= 0.0f`), never visual transition scalars.
3. **Clean Up External Handles in `cel_cancel`**: Any non-arena resource opened before a `cel_wait` or `cel_await` suspension point must be released in `cel_cancel { ... }` so structural unmount never leaks handles.
