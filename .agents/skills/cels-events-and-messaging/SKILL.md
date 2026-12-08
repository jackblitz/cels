---
name: cels-events-and-messaging
description: Provide technical guidance on CELS 1.0 2-tier messaging (intra-session cel_signal/cel_connect and cross-session/thread cel_broadcast/cel_subscribe), CelEngine session coordination, and cooperative task awaiting with cel_await.
license: Apache-2.0
compatibility: ISO C99 (-std=c99), CMake 3.20+, GCC/Clang (including clang-cl)
metadata:
  author: CELS Authors
  version: "1.0.0"
  last-updated: '2026-12-08'
  category: messaging
  keywords:
    - signals
    - broadcasts
    - cel_signal
    - cel_connect
    - cel_broadcast
    - cel_subscribe
    - cel_await
    - CelEngine
    - actor-model
    - C99
---

# CELS 1.0 Messaging Guide: 2-Tier Signals, Broadcasts & `cel_await`

CELS 1.0 routes discrete events and cross-thread messages through an unambiguous **2-Tier Messaging Architecture** backed by zero-allocation circular buffers, paired with unified `cel_await` suspension inside `CelTask` coroutines.

```
         ┌──────────────────────────────────────────────────────────────┐
         │    Tier 2: Engine Broadcast Bus (cel_broadcast / subscribe)  │
         │    Thread-safe ring across worker sessions & foreign threads │
         └──────────────┬────────────────────────────────┬──────────────┘
                        │                                │
                        ▼                                ▼
         ┌─────────────────────────────┐  ┌─────────────────────────────┐
         │       Main CelSession       │  │      Worker CelSession      │
         │  ┌───────────────────────┐  │  │  ┌───────────────────────┐  │
         │  │ Ancestor / Owner      │  │  │  │ Subscriber / Task     │  │
         │  │ cel_connect(Sig, s)   │  │  │  │ cel_subscribe(Msg, m) │  │
         │  │          ▲            │  │  │  │ cel_await(Msg, &out)  │  │
         │  │          │ Tier 1     │  │  │  └───────────────────────┘  │
         │  │ cel_signal(Sig, ...)  │  │  └─────────────────────────────┘
         │  │ Leaf Composable       │  │
         │  └───────────────────────┘  │
         └─────────────────────────────┘
```

---

## 1. The Two Messaging Tiers

| Tier | Producer | Consumer | Thread Affinity & Timing | Primary Use Case |
| :--- | :--- | :--- | :--- | :--- |
| **Tier 1: Intra-Session Signal** | `cel_signal(Type[, .field = val, ...])` | `cel_connect(Type[, var]) { ... }` | Single owning session thread · **0 locks** · **0-frame immediate convergence** within the active `step` | UI widget actions, child-to-parent commands, local workflow triggers |
| **Tier 2: Cross-Session / Thread Broadcast** | `cel_broadcast([(&engine), ]Type[, .field = val, ...])` | `cel_subscribe(Type[, var]) { ... }` | Any engine session, worker thread, or foreign OS thread · Mutex-guarded monotonic ring drained by each session on its own thread | Worker-to-UI telemetry, background I/O completion, multi-session pub-sub |

Both tiers declare message contracts with **`CelData`** (supporting both 0-field triggers and typed payload structs with defaults):

```c
#include <cels/cels.h>

/* 0-field trigger contract */
CelData(ResetCounterSignal);

/* Payload contracts with defaults */
CelData(AdjustCountSignal,
    (int32_t, delta, 1)
);

CelData(ChunkIndexedBroadcast,
    (uint32_t, chunkId,    0u),
    (uint32_t, byteLength, 0u)
);
```

---

## 2. Tier 1: Intra-Session Signals (`cel_signal` $\leftrightarrow$ `cel_connect`)

`cel_signal` posts into the active session's lock-free queue and schedules connected listeners for immediate re-evaluation during the **same** `Cel.Session.step(&session, dtMs)` call.

- **0-arg trigger**: `cel_signal(ResetCounterSignal);`
- **Direct kwargs payload**: `cel_signal(AdjustCountSignal, .delta = 5);` *(omitted fields inherit `CelData` defaults; explicit `0` overrides are preserved)*
- **1-arg trigger handler**: `cel_connect(ResetCounterSignal) { ... }`
- **2-arg payload handler**: `cel_connect(AdjustCountSignal, sig) { ... }`

```c
CelData(CounterState, (int32_t, value, 0));

CelComposable(ActionStrip, bool, addClicked, bool, resetClicked) {
    if (addClicked)   { cel_signal(AdjustCountSignal, .delta = 5); }
    if (resetClicked) { cel_signal(ResetCounterSignal); }
}

CelComposition(CounterRoot) {
    CounterState *st = cel_state(CounterState);

    cel_connect(ResetCounterSignal) {
        cel_mutate(st) { this->value = 0; }
    }

    cel_connect(AdjustCountSignal, sig) {
        cel_mutate(st) { this->value += sig->delta; }
    }

    ActionStrip(false, false);
}
```

---

## 3. Tier 2: Cross-Session & Cross-Thread Broadcasts (`cel_broadcast` $\leftrightarrow$ `cel_subscribe`)

`cel_broadcast` is overloaded on its first argument so it works seamlessly from both engine-managed contexts and external OS threads:

1. **Ambient Form** *(inside any `CelComposition`, `CelComposable`, `CelTask`, or `CelEngine`-spawned worker)*:
   ```c
   cel_broadcast(ChunkIndexedBroadcast, .chunkId = 1u, .byteLength = 65536u);
   ```
2. **Explicit Engine Form** *(from foreign OS threads, audio callbacks, or `main()`)*:
   ```c
   /* Parenthesize (&engine) as the first argument: */
   cel_broadcast((&engine), ChunkIndexedBroadcast, .chunkId = 2u, .byteLength = 32768u);
   ```
   *(Imperative callers can also invoke `Cel.Engine.broadcast(&engine, ...)` directly.)*

Each supervised `CelSession` (`Cel.Engine.mainSession(&engine)` and worker sessions created via `Cel.Engine.spawnSession(...)`) maintains its own monotonic read cursor and drains new broadcasts on its own thread at the start of `step`:

```c
CelData(IndexMonitorState,
    (uint32_t, chunksDone, 0u),
    (uint32_t, totalBytes, 0u)
);

CelComposition(IndexMonitorRoot) {
    IndexMonitorState *mon = cel_state(IndexMonitorState);

    cel_subscribe(ChunkIndexedBroadcast, msg) {
        cel_mutate(mon) {
            this->chunksDone += 1u;
            this->totalBytes += msg->byteLength;
        }
    }
}
```

---

## 4. Cooperative Coroutine Awaiting (`cel_await`)

Inside `CelTask` (`cel_run { ... }`), `cel_await` suspends the task fiber without blocking the OS thread until a matching signal or broadcast arrives on the session—or an optional deterministic `timeoutMs` (driven by session `dtMs`) expires:

- **`bool cel_await(Type, &outMsg)`**: Suspends until `Type` arrives; copies payload into `outMsg` and returns `true`.
- **`bool cel_await(Type, &outMsg, timeoutMs)`**: Suspends until `Type` arrives (`true`) or `timeoutMs` elapses on the session clock (`false`).

```c
CelTask(IndexBatchTask, IndexMonitorState *, mon) {
    cel_cancel {
        /* Runs automatically if parent composable unmounts while awaiting */
    }
    cel_run {
        ChunkIndexedBroadcast msg = {0};
        if (cel_await(ChunkIndexedBroadcast, &msg, 500u)) {
            cel_mutate(mon) {
                this->chunksDone += 1u;
                this->totalBytes += msg.byteLength;
            }
        }
    }
}
```

---

## 5. Messaging Invariants & Best Practices

1. **Strict Actor Isolation**: Never mutate another session's `cel_state` across threads. Always publish a `cel_broadcast` (or intra-session `cel_signal`) and perform `cel_mutate(ptr)` inside the owning session's `cel_subscribe` or `cel_connect` block.
2. **Guard Emissions**: Composable bodies re-run whenever invalidated. Always gate `cel_signal` and `cel_broadcast` behind discrete state transitions, input triggers, or `onAttach` / `CelTask` steps—never emit unconditionally on every render pass.
3. **Value Payloads Only**: Keep message structs small (`<= 128` bytes) and self-contained value types (`uint32_t`, `float`, `bool`, generational handles, fixed arrays, or arena-outliving `CelStr` literals). Never pass pointers to transient C stack locals across `cel_broadcast`.
