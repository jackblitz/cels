# 08. Events, Signals & Cross-Thread Broadcasts

While hoisted reactive state (`cel_state`, `Cel.State.watch`, `cel_mutate`) represents **continuous state**, interactive applications also need **discrete messages**: child widgets notifying an ancestor owner, background worker threads publishing indexing progress, and `CelTask` coroutines awaiting responses with deterministic timeouts.

CELS 1.0 provides a race-free, zero-allocation **2-Tier Messaging Architecture**:

| Tier | Producer | Consumer | Scope & Concurrency | Latency |
| :--- | :--- | :--- | :--- | :--- |
| **Tier 1: Intra-Session Signal** | `cel_signal(Type[, .field = val, ...])` | `cel_connect(Type[, sig]) { ... }` | Single owning `CelSession` thread (zero locks) | **0-frame** (converges in the same `step`) |
| **Tier 2: Cross-Session / Thread Broadcast** | `cel_broadcast([(&engine), ]Type[, ...])` | `cel_subscribe(Type[, msg]) { ... }` | Engine-wide thread-safe monotonic ring across all sessions & OS threads | Next `step` drain on each subscriber session |

---

## 1. Declaring Message Contracts (`CelData`)

Declare both 0-field triggers and typed payload messages with `CelData`:

```c
#include <cels/cels.h>

/* 0-field trigger signal */
CelData(ClearLogSignal);

/* Payload signal with defaults */
CelData(CommandSubmittedSignal,
    (CelStr,  command, { "help", 4u }),
    (int32_t, priority, 1)
);

/* Cross-thread broadcast payload */
CelData(WorkerMetricsBroadcast,
    (uint32_t, jobsCompleted, 0u),
    (uint32_t, bytesProcessed, 0u)
);
```

---

## 2. Tier 1: Intra-Session Signals (`cel_signal` $\leftrightarrow$ `cel_connect`)

Use `cel_signal` and `cel_connect` for communication within a single `CelSession` tree. Signals never take mutex locks and trigger an immediate intra-step drain pass so state mutations settle before `Cel.Session.step` returns:

```c
CelData(ConsoleState,
    (uint32_t, commandCount, 0u),
    (CelStr,   lastCommand,  { "", 0u })
);

CelComposable(CommandPromptRow, bool, enterPressed, bool, clearPressed) {
    if (clearPressed) {
        cel_signal(ClearLogSignal); /* 0-arg trigger */
    }
    if (enterPressed) {
        /* Direct kwargs payload (omitted priority uses default 1) */
        cel_signal(CommandSubmittedSignal, .command = CelStr("build --release"));
    }
}

CelComposition(ConsoleRoot) {
    ConsoleState *con = cel_state(ConsoleState);

    /* 1-arg trigger receiver (zero unused-variable boilerplate) */
    cel_connect(ClearLogSignal) {
        cel_mutate(con) {
            this->commandCount = 0u;
            this->lastCommand  = CelStr("");
        }
    }

    /* 2-arg typed payload receiver */
    cel_connect(CommandSubmittedSignal, sig) {
        cel_mutate(con) {
            this->commandCount += 1u;
            this->lastCommand   = sig->command;
        }
    }

    CommandPromptRow(false, false);
}
```

---

## 3. Tier 2: Cross-Session & Cross-Thread Broadcasts (`cel_broadcast` $\leftrightarrow$ `cel_subscribe`)

When `CelEngine` supervises multiple sessions (`Cel.Engine.mainSession(&engine)` plus secondary/worker sessions via `Cel.Engine.spawnSession`) or external OS threads (`CELS_ENABLE_THREADS=ON`), communicate across boundaries via `cel_broadcast` and `cel_subscribe`.

### Overloaded `cel_broadcast` Forms

1. **Ambient Engine/Session Form** *(inside any `CelComposition`, `CelComposable`, `CelTask`, or engine-spawned thread)*:
   ```c
   cel_broadcast(WorkerMetricsBroadcast, .jobsCompleted = 4u, .bytesProcessed = 65536u);
   ```
2. **Explicit Engine Form** *(from foreign OS threads, audio/IO callbacks, or `main()`)*:
   Wrap the engine pointer in parentheses as the first argument:
   ```c
   cel_broadcast((&engine), WorkerMetricsBroadcast, .jobsCompleted = 1u, .bytesProcessed = 4096u);
   ```
   *(Imperative C code may also call `Cel.Engine.broadcast(&engine, ...)` directly.)*

### Thread-Safe Per-Session Drain (`cel_subscribe`)

No thread ever writes directly into another thread's `CelSession`. Instead, `CelEngine` appends broadcasts to a mutex-guarded monotonic ring, and each `CelSession` copies unread entries into its own queue on its own thread at the top of `step`:

```c
CelComposition(TelemetryDashboard) {
    WorkerMetricsBroadcast *totals = cel_state(WorkerMetricsBroadcast);

    cel_subscribe(WorkerMetricsBroadcast, msg) {
        cel_mutate(totals) {
            this->jobsCompleted  += msg->jobsCompleted;
            this->bytesProcessed += msg->bytesProcessed;
        }
    }
}
```

---

## 4. Awaiting Messages Inside Coroutines (`cel_await`)

Inside a `CelTask` (`cel_run { ... }`), `cel_await` suspends the coroutine fiber non-blockingly until a matching signal or broadcast arrives on the session:

```c
CelTask(BatchCoordinatorTask, ConsoleState *, con) {
    cel_cancel {
        /* Cleanup on structural unmount */
    }
    cel_run {
        /* 1. Unbounded wait for an intra-session signal */
        CommandSubmittedSignal cmd = {0};
        (void)cel_await(CommandSubmittedSignal, &cmd);

        /* 2. Deterministic timeout-guarded wait (500 ms on session dtMs clock) */
        WorkerMetricsBroadcast metrics = {0};
        if (cel_await(WorkerMetricsBroadcast, &metrics, 500u)) {
            cel_mutate(con) {
                this->commandCount += metrics.jobsCompleted;
            }
        }
    }
}
```

---

## 5. Multi-Session `CelEngine` Lifecycle Summary

```c
int RunMultiSessionApp(void) {
    cel_auto CelEngine engine = {0};
    if (Cel.Engine.create(&engine, .profile = CEL_PROFILE_TUI_256K) != CEL_OK) {
        CelError.print();
        return 1;
    }

    CelSession *mainSess = Cel.Engine.mainSession(&engine);
    Cel.Session.attachRoot(mainSess, CEL_ID("Dashboard"), TelemetryDashboard, NULL);

    /* Optionally spawn a background worker session */
    (void)Cel.Engine.spawnSession(
        &engine, CelStr("indexer"), CEL_PROFILE_MICRO_16K, ConsoleRoot, NULL, 16u);

    cel_broadcast((&engine), WorkerMetricsBroadcast, .jobsCompleted = 2u, .bytesProcessed = 8192u);

    for (uint32_t frame = 0u; frame < 30u && !Cel.Engine.shouldQuit(&engine); ++frame) {
        Cel.Engine.step(&engine, 16.0f);
    }

    Cel.Engine.requestQuit(&engine);
    return 0; /* cel_auto calls Cel.Engine.drop(&engine), joining workers cleanly */
}
```

---

## 6. Best Practices & Pitfalls

- **Actor Isolation**: Sessions mutate **only** their own `cel_state` via `cel_mutate(ptr)`. Never share a `cel_state` pointer for mutation across threads; send a `cel_broadcast` instead.
- **Guard Emissions**: Always trigger `cel_signal` and `cel_broadcast` from discrete events, input transitions, `onAttach`, or `CelTask` steps—never unconditionally on every composable render pass.
- **Use `cel_state` for Continuous Values**: Do not emit 60+ FPS cursor coordinates or sliders as discrete broadcasts when hoisted `cel_state` or `cel_transition` models the latest value cleanly.

---

## Next Steps

- Consult the [API Cheat Sheet](../reference/api-cheat-sheet.md) for a single-page lookup of every CELS 1.0 declaration, service, directive, and lifecycle clause.
