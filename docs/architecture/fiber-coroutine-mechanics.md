# CELS Architecture: Stackful Cooperative Fibers & Coroutine Mechanics

## 1. Why Stackful Fibers Instead of Stackless `switch` Macros?

Interactive tools, networked dashboards, and games routinely need multi-frame procedural workflows: DNS/socket handshakes with timeouts, staged asset pipelines, retry loops, and timed cutscenes.

Stackless C coroutine macros based on Duff's Device (`switch (__LINE__)`) break down in real systems:
1. **Destroyed Local Stack Frame**: Local C variables do not survive across suspension points.
2. **Broken `switch` Control Flow**: Yielding inside an ordinary C `switch` statement collides with the hidden `case` labels.
3. **Top-Level-Only Suspension**: Helper functions called by a coroutine cannot suspend on its behalf.

When `CELS_ENABLE_TASKS=ON` (default), CELS 1.0 implements **true stackful cooperative coroutines (`CelTask`)** behind an opaque platform firewall:
- Full C call frames, local variables, loops, `switch` statements, and nested helper subroutines survive intact across `cel_wait(ms)`, `cel_yield()`, and `cel_await(Type, &out[, timeoutMs])`.
- Tasks mount directly as slot-table nodes: if their parent `CelComposable` unmounts mid-flight, CELS automatically executes `cel_cancel { ... }` and reclaims the fiber stack—eliminating zombie background callbacks.

```
Session Thread (Cel.Session.step(&session, dtMs)):
  │
  ├── CelTaskStep() ──► Checks wakeAtMs <= session->elapsedClockMs (0 context switch while waiting!)
  │        │
  │        ▼ (Saves caller registers & SP/IP; sets s_tlsActiveTask)
  │   [ CelTask Fiber Stack ]
  │     ├── Local C variables & nested helper calls preserved
  │     ├── cel_wait(150u) or cel_await(AckMsg, &ack, 500u)
  │     └── Switches back to callerFiber (0 OS thread blocking!)
  │
  ▼
Continues evaluating sibling composables in the same frame step
```

---

## 2. Opaque Platform Firewall & Freestanding Toggle

### 2.1 Zero Public OS Headers in `include/cels/`

Public headers (`include/cels/task.h`) forward-declare only an opaque C99 struct:

```c
typedef struct CelFiber CelFiber;
```

All OS-specific context-switching headers (`<windows.h>`, `<ucontext.h>`) are strictly isolated inside `src/platform/fiber_platform.c` and private `src/platform/fiber_internal.h`—never leaking Win32 or POSIX symbols into consumer translation units.

### 2.2 Platform Backends (`src/platform/fiber_platform.c`)

- **Windows (`_WIN32`)**: Uses native Win32 Fibers (`ConvertThreadToFiber`, `CreateFiberEx` with `FIBER_FLAG_FLOAT_SWITCH` to preserve SSE/AVX vector registers, `SwitchToFiber`, `DeleteFiber`). Context switches execute in ~25–40 CPU cycles entirely in user mode.
- **POSIX (Linux / macOS / BSD)**: Allocates `(ucontext_t, entryFn, param, 64B-aligned stack[])` in a **single contiguous block** (eliminating multi-`malloc` overhead per task) and switches registers via `swapcontext`.
- **Freestanding Mode (`-DCELS_ENABLE_TASKS=OFF`)**: Compiles out `fiber_platform.c`'s OS includes completely so bare-metal MCU and single-threaded embedded builds link zero fiber or `ucontext` symbols.

---

## 3. Slot-Pinned Task State & Parameter Boxing

Each `cel_task(TaskName, ...)` call site stores a persistent `_CelTaskBox_##TaskName` inside the session's nonmoving `dataArena` containing a `CelTaskState` header plus value-copied task parameters (`0..4` typed arguments):

```c
typedef struct CelTaskStatus {
    bool isRunning;
    bool isDone;
    bool isCancelled;
} CelTaskStatus;

typedef struct CelTaskState {
    double    wakeAtMs;       /* Deterministic session->elapsedClockMs deadline */
    CelFiber *taskFiber;      /* Lazily created coroutine stack & context       */
    CelFiber *callerFiber;    /* Session thread return fiber                    */
    uint64_t  groupKey;       /* Owning slot-table group key for invalidation   */
    bool      isRunning;
    bool      isWaitingTimer;
    bool      isDone;
    bool      isCancelled;
    bool      cancelHookRan;
    uint8_t   _pad0[3];
} CelTaskState;
```

### Deep-Stack Suspension via Thread-Local Active Task

During `CelTaskStep`, CELS binds `s_tlsActiveTask` and sets `session->isExecutingTask = true` (permitting safe `cel_mutate(ptr)` calls inside coroutines) before switching into `state->taskFiber`. Because `cel_wait`, `cel_yield`, `cel_await`, and `cel_task_cancel` resolve the active task from `s_tlsActiveTask` rather than hidden macro local variables, **any C99 helper function called from `cel_run` can suspend or await seamlessly**.

---

## 4. Deterministic `dtMs` Timers & Zero-Switch Waiting

Unlike wall-clock coroutines that call `clock_gettime()` mid-frame and behave non-deterministically under debugger pauses or CI load, CELS tasks run strictly on the session's monotonic virtual clock (`session->elapsedClockMs`), advanced once per `Cel.Session.step(&session, dtMs)`:

1. **`cel_wait(150u)`**:
   Sets `state->wakeAtMs = session->elapsedClockMs + 150.0`, marks `state->isWaitingTimer = true`, queues `state->groupKey` for next-step polling, and switches back to `state->callerFiber`.
2. **Zero Fiber Switches While Waiting**:
   On subsequent steps while `session->elapsedClockMs < state->wakeAtMs`, `CelTaskStep` checks the deadline on the main stack and returns in a few nanoseconds **without switching into the fiber stack**.
3. **`cel_await(Type, &outMsg[, timeoutMs])`**:
   Registers a `CelTaskEventWaiter` in `session->eventQueue` (with optional `deadlineMs = session->elapsedClockMs + timeoutMs`). The fiber stays suspended with zero polling switches until either a matching `cel_signal` / `cel_broadcast` wakes the waiter (`true`) or `elapsedClockMs >= deadlineMs` expires (`false`).

---

## 5. Unmount Teardown & `cel_cancel` Lifecycle Guarantee

Every mounted `CelTask` binds a slot-table `onDetach` cleanup hook. If the enclosing `CelComposable` unmounts—or stops entering the `cel_key` branch that mounts `cel_task(...)`—while the task is still in flight (`!isDone && !isCancelled`):

1. `CelPruneSubtree` fires the task's LIFO cleanup hook on the session stack.
2. The task marks `isCancelled = true` and executes its `cel_cancel { ... }` block with full access to its boxed parameters (and `session->isExecutingTask = true`, so `cel_mutate(ptr)` cleanup transitions are 100% legal).
3. `CelFiberDestroy` immediately releases the fiber stack, guaranteeing that **no coroutine can ever outlive its owning composition subtree or touch unmounted state**.
