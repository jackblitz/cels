# 05. Tasks & Cooperative Coroutines (`CelTask`)

Declarative composition excels at projecting state into views, while real-world applications also require **multi-step asynchronous workflows**: network handshakes with timeouts, staged file indexing, retry backoffs, and timed sequences.

When `CELS_ENABLE_TASKS=ON` (default), CELS 1.0 provides **`CelTask`** — a stackful, fiber-backed cooperative coroutine DSL tied directly to slot-table mount lifetimes.

---

## 1. Mental Model of a `CelTask`

Unlike a `CelComposable` that runs from top to bottom during a single evaluation pass, a `CelTask`:
1. **Preserves Full C Call Stacks**: Local variables, loops, `switch` blocks, and nested C99 helper calls remain intact across suspension points.
2. **Advances Deterministically on `dtMs`**: `cel_wait(ms)` and `cel_await(..., timeoutMs)` measure virtual elapsed time from `Cel.Session.step(&session, dtMs)`—never calling mid-frame OS wall-clock syscalls or blocking the session thread.
3. **Guarantees Unmount Teardown (`cel_cancel`)**: If the enclosing composable unmounts while the task is suspended, CELS automatically runs `cel_cancel { ... }` and frees the fiber stack.

```
┌────────────────────────────────────────────────────────────────┐
│ CelTask(HandshakeTask, NetworkState *, net, CelStr, host)      │
│                                                                │
│  cel_cancel {                                                  │
│      /* Runs on unmount OR cel_task_cancel() */                │
│      cel_mutate(net) { this->connecting = false; }             │
│  }                                                             │
│                                                                │
│  cel_run {                                                     │
│      cel_wait(200u);                        /* 200 ms delay */ │
│      HandshakeAck ack = {0};                                   │
│      if (cel_await(HandshakeAck, &ack, 500u)) {                │
│          cel_mutate(net) { this->connected = true; }           │
│      }                                                         │
│  }                                                             │
└────────────────────────────────────────────────────────────────┘
```

---

## 2. Declaring a Task (`CelTask`)

Declare a task at file scope with `0` to `4` typed parameter pairs. The `cel_cancel` block is optional (recommended whenever state or external handles need cleanup on abort):

```c
#include <cels/cels.h>

typedef enum NetStatus {
    NET_IDLE       = 0,
    NET_RESOLVING  = 1,
    NET_HANDSHAKE  = 2,
    NET_CONNECTED  = 3,
    NET_CANCELLED  = 4
} NetStatus;

CelData(NetworkState,
    (CelStr,   endpoint,        { "none", 4u }),
    (uint32_t, packetsReceived, 0u),
    (int32_t,  status,          NET_IDLE),
    (bool,     isConnecting,    false)
);

CelTask(NetworkConnectTask, NetworkState *, net, CelStr, endpoint) {
    cel_cancel {
        cel_mutate(net) {
            this->status       = NET_CANCELLED;
            this->isConnecting = false;
        }
    }

    cel_run {
        cel_mutate(net) {
            this->endpoint = endpoint;
            this->status   = NET_RESOLVING;
        }
        cel_wait(200u);

        cel_mutate(net) {
            this->status = NET_HANDSHAKE;
        }
        cel_wait(250u);

        cel_mutate(net) {
            this->status = NET_CONNECTED;
        }

        while (true) {
            cel_wait(100u);
            cel_mutate(net) {
                this->packetsReceived += 1u;
            }
        }
    }
}
```

---

## 3. Mounting & Observing Tasks (`cel_task`)

Invoke `cel_task(TaskName, ...)` inside any `CelComposition` or `CelComposable`. It returns a `CelTaskStatus` value struct (`{ bool isRunning; bool isDone; bool isCancelled; }`) directly in registers:

```c
CelComposable(NetworkMonitorPanel, NetworkState *, net) {
    if (Cel.State.watch(net) == NULL) {
        return;
    }

    if (net->isConnecting) {
        cel_key(CEL_ID("Net_ActiveConnectTask")) {
            const CelTaskStatus st = cel_task(
                NetworkConnectTask, net, CelStr("127.0.0.1:7777"));
            (void)st;
        }
    }
}
```

### Automatic Unmount Cancellation
Watch what happens when `net->isConnecting` flips from `true` to `false`:
1. `NetworkMonitorPanel` re-evaluates and skips `cel_key(CEL_ID("Net_ActiveConnectTask"))`.
2. `CelPruneSubtree` prunes the task's group and invokes its LIFO cleanup hook.
3. `cel_cancel { ... }` executes immediately (with `net` and `endpoint` intact in boxed slot storage), setting `status = NET_CANCELLED`, and destroys the fiber stack.

---

## 4. Coroutine Suspension & Control Operators

All five task operators work directly inside `cel_run { ... }` **and** inside ordinary C99 helper functions called by `cel_run`:

| Operator | Signature | Behavior |
| :--- | :--- | :--- |
| **`cel_wait`** | `cel_wait(uint32_t delayMs)` | Suspends the fiber until session `elapsedClockMs` advances by `delayMs`. Zero fiber switches occur on intermediate frames while waiting. |
| **`cel_yield`** | `cel_yield()` | Suspends the fiber for the remainder of the current pass and resumes on the next `step`. |
| **`cel_await`** | `bool cel_await(Type, &outMsg)` | Suspends the fiber until a signal or broadcast of `Type` arrives on the session, copying the payload into `outMsg`. |
| **`cel_await` (timed)** | `bool cel_await(Type, &outMsg, uint32_t timeoutMs)` | Suspends until `Type` arrives (`true`) or `timeoutMs` elapses on the session clock (`false`). |
| **`cel_task_cancel`** | `cel_task_cancel()` | Aborts the active task from any call depth, runs `cel_cancel { ... }`, and terminates the fiber. |

For multi-step event workflows combining `cel_await` with signals and cross-thread broadcasts, see [08. Events, Signals & Broadcasts](08-events-signals-broadcasts.md).

---

## 5. Best Practices & Pitfalls

- **Never Call Blocking OS Sleeps**: Calling OS `sleep` or synchronous blocking socket reads inside `cel_run` stalls the entire session thread. Use `cel_wait(ms)` for delays and offload blocking OS I/O to worker threads publishing `cel_broadcast` messages awaited via `cel_await`.
- **Wrap Conditional `cel_task` Mounts in `cel_key`**: Keying conditional task branches guarantees clean slot pruning and immediate `cel_cancel` invocation when toggled off.
- **Freestanding Builds (`-DCELS_ENABLE_TASKS=OFF`)**: On bare-metal targets without fiber contexts, disable `CELS_ENABLE_TASKS` to compile out `src/platform/fiber_platform.c` cleanly.

---

## Next Steps

- Proceed to [06. Transitions & Declarative Motion](06-transitions-and-motion.md) to pair discrete state changes with smooth, deterministic easing curves via `cel_transition`.
