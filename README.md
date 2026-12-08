# CELS

CELS is a declarative reactive composition and language-ergonomics library for strict ISO C99 (`-std=c99 -Wall -Wextra -Wpedantic -Werror`). It ships as a zero-dependency static library behind a single `#include <cels/cels.h>` header and the `Cel::Cels` CMake target, leaking zero OS headers (`<windows.h>`, `<pthread.h>`) into public includes.

## Why CELS?

Writing stateful UIs, terminal dashboards, tools, or scene hierarchies in C99 usually means choosing between fragile manual callback/malloc bookkeeping and migrating to C++ or Rust. CELS solves four concrete systems-programming problems directly in ISO C99 (compiled with GCC or Clang, including `clang-cl` on Windows):

1. **Ergonomic C99 Memory, Strings & Data**: Scoped bump arenas (`CelArena`, `CelRetain`, `CelSlabArena`) unwind automatically on `}` or early `return`. `CelString.format` formats text into a 256 KiB thread-local scratch ring with zero arena arguments. `CelData` and `CelInit` declare structs, zero-preserving named defaults, and runtime field reflection (`cel_schema`) in one place, paired with 64-bit generational handles (`CEL_DEFINE_HANDLE`, `CelSlotPool`) and quiet thread-local diagnostics (`CelError`).
2. **Declarative Slot-Table Composition**: Functions declared with `CelComposition` and `CelComposable` describe *what* structure exists for the current state (`cel_key`, `CelLifecycle`, `onAttach`/`onDetach`). Unchanged subtrees skip in $O(1)$ inside a ~2 KiB `CelSession` control block with zero runtime `malloc` or `free` calls during recomposition.
3. **Hoisted Double-Buffered Reactive State**: Positional `cel_state(T)` cells initialize automatically from `CelData` defaults, pass down the call tree as ordinary C pointers, validate subscriptions via `Cel.State.watch(ptr)`, and commit staged `cel_mutate(ptr)` snapshots atomically with `memcmp` dirty invalidation and same-frame convergence.
4. **Built-In Concurrency & Cooperative Coroutines**: Intra-frame signals (`cel_signal` / `cel_connect`), thread-safe cross-session/thread pub-sub (`cel_broadcast` / `cel_subscribe`), and lifecycle-bound stackful coroutines (`CelTask`, `cel_wait`, `cel_await`) run behind opaque C99 handles and compile out cleanly for freestanding targets.

---

## Quick Example

```c
#include <cels/cels.h>
#include <stdio.h>

CelData(CounterState,
    (int32_t, count, 0),
    (int32_t, limit, 10)
);
CelData(AddCountSignal, (int32_t, delta, 1));

CelComposable(CounterReadout, const CounterState *, st) {
    if (Cel.State.watch(st) == NULL) { return; }
    const CelStr line = CelString.format("count = %d / %d", st->count, st->limit);
    printf("%.*s\n", CEL_STR_FMT(line));
}

CelComposable(InputTrigger, int32_t, pendingDelta) {
    if (pendingDelta != 0) { cel_signal(AddCountSignal, .delta = pendingDelta); }
}

CelComposition(CounterApp, const int32_t *, delta) {
    CounterState *st = cel_state(CounterState);
    cel_connect(AddCountSignal, sig) {
        cel_mutate(st) { this->count += sig->delta; }
    }
    InputTrigger(delta != NULL ? *delta : 0);
    CounterReadout(st);
}

int main(void) {
    cel_auto CelSession session = {0};
    int32_t pendingDelta = 5;
    if (Cel.Session.create(&session, .profile = CEL_PROFILE_TUI_256K) != CEL_OK) {
        CelError.print();
        return 1;
    }

    Cel.Session.attachRoot(&session, CEL_ID("App"), CounterApp, &pendingDelta);
    Cel.Session.step(&session, 16.0f); /* Signal -> cel_mutate -> CounterReadout in 1 step */

    pendingDelta = 0;
    Cel.Session.step(&session, 16.0f); /* Clean tree: CounterReadout skipped in O(1) */
    return 0;
}
```

---

## API Overview

`#include <cels/cels.h>` exposes a unified `Cel.` service root (`Cel.State`, `Cel.Session`, `Cel.Engine`, `Cel.SlotPool`) alongside companion services (`CelError`, `CelMemory`, `CelString`, `CelSchema`). An optional header-only `<cels/cels.hpp>` overlay provides C++20 RAII arena guards with zero ABI changes.

### Data, Defaults & Reflection

`CelData` emits a `typedef struct`, a default value instance, and a `CelStructSchema` table (`cel_schema(T)`) in a single declaration. `CelInit` applies declared defaults while preserving explicit `0`, `0.0f`, and `false` overrides.

```c
CelData(EndpointConfig,
    (CelStr,   host,       { "127.0.0.1", 9u }),
    (uint32_t, port,       8080u),
    (uint32_t, maxRetries, 3u),
    (bool,     useTls,     true)
);

const EndpointConfig prod  = CelInit(EndpointConfig);
const EndpointConfig local = CelInit(EndpointConfig, .maxRetries = 0u, .useTls = false);
const CelStructSchema *schema = cel_schema(EndpointConfig);
```

### Scoped Bump Arenas & Zero-Arena Strings

`CelString.format` writes into a 256 KiB thread-local ring without an arena block. `CelArena` opens a scoped bump arena that rewinds automatically on `}` or early `return`; `CelRetain` promotes surviving allocations into the caller's outer arena; `CelSlabArena` carves a fixed 64B-aligned stack buffer with zero OS syscalls; `CelMemory` (`CelMem`) manages explicit long-lived subsystem arenas.

```c
CelResult FormatEndpointUri(EndpointConfig cfg, CelStr *outUri) {
    CelArena {
        EndpointConfig *copy = CelAlloc(EndpointConfig);
        if (copy == NULL) {
            return CEL_ERR_OUT_OF_MEMORY; /* CelArena rewinds automatically on return */
        }
        *copy = cfg;
        CelRetain {
            *outUri = CelString.retain(CelString.format(
                "%s://%.*s:%u", copy->useTls ? "tls" : "tcp", CEL_STR_FMT(copy->host), copy->port));
            return CEL_OK; /* copy freed; *outUri survives in caller's arena */
        }
    }
    return CEL_OK;
}

/* Zero-syscall 64B-aligned fixed stack-buffer arena for tight/embedded budgets: */
CelSlabArena(CEL_KB(16)) {
    uint32_t *offsets = CelAllocArray(uint32_t, 64u);
    (void)offsets;
}
```

### Error Handling & Generational Handles

Fallible operations return `CelResult` (`CEL_OK == 0`) and record structured diagnostics in thread-local `CelError` storage without `stderr` noise. `CEL_DEFINE_HANDLE` defines a 64-bit `{ id, generation }` handle paired with $O(1)$ `CelSlotPool` lookup and generation bumping on free.

```c
CEL_DEFINE_HANDLE(EndpointHandle)

if (cfg.port == 0u) {
    return CelError.report(CEL_ERR_INVALID_ARG, "net", cel_source_here(), "Port must be non-zero");
}

CelSlotPool pool = {0};
(void)CelPoolInit(&pool, NULL, EndpointConfig, 64u);
const EndpointHandle h = CelPoolAdd(&pool, EndpointHandle, EndpointConfig, &cfg);
const EndpointConfig *resolved = CelPoolGet(&pool, EndpointHandle, EndpointConfig, h);
(void)CelPoolFree(&pool, EndpointHandle, h); /* Bumps generation; stale handles return NULL */
```

### Compositions, State, Context & Lifecycles

State is hoisted by pointer (`cel_state`), watched at the narrowest consumer (`Cel.State.watch(ptr)`), and mutated only inside event handlers, tasks, or host callbacks (`cel_mutate(ptr)`). `CelProvider` pins value-copied ambient `CelContext` data in slot memory; `cel_key` disambiguates conditional branches; `onAttach`/`onDetach` run deterministic mount/LIFO teardown; `cel_transition` eases scalars via injected `dtMs`. `Cel.Session` also provides pure in-memory `invalidateAll`, `visitStates`, `hydrateState`, and `setMigrateHook` primitives for external hot-reload hosts.

```c
CelContext(ThemeContext,
    (uint32_t, accentHex, 0x3B82F6u),
    (uint32_t, compact,   1u)
);

CelComposable(DrawerPanel, const PanelState *, panel) {
    onAttach { /* Runs once on initial mount */ }
    onDetach { /* Runs in LIFO order when pruned */ }

    if (Cel.State.watch(panel) == NULL) { return; }
    const ThemeContext *theme = cel_context(ThemeContext);
    const float openness = cel_transition(panel->open ? 1.0f : 0.0f,
        .durationMs = 180u, .curve = CEL_EASE_OUT_CUBIC);
    (void)theme; (void)openness;

    if (panel->open) {
        cel_key(CEL_ID("Drawer_Open"))   { OpenBody(); }
    } else {
        cel_key(CEL_ID("Drawer_Closed")) { CollapsedStrip(); }
    }
}

CelComposition(WorkspaceRoot) {
    PanelState *panel = cel_state(PanelState);
    CelProvider(ThemeContext, .accentHex = 0x3B82F6u, .compact = 1u) {
        DrawerPanel(panel);
    }
}
```

### Signals, Cross-Thread Broadcasts & Tasks

`cel_signal` and `cel_connect` route zero-lock events within a session and converge in the same step. `cel_broadcast` and `cel_subscribe` deliver thread-safe messages across `CelEngine` worker sessions and external OS threads. `CelTask` binds cooperative coroutines to composition mount lifetimes, running `cel_cancel` automatically if unmounted mid-flight.

```c
CelTask(SyncWorkerTask, SyncState *, sync) {
    cel_cancel { cel_mutate(sync) { this->active = 0u; } }
    cel_run {
        cel_wait(150u); /* Non-blocking delay driven by session dtMs */
        ChunkIndexed msg = {0};
        if (cel_await(ChunkIndexed, &msg, 500u)) {
            cel_mutate(sync) { this->bytesIndexed += msg.bytes; }
        }
        cel_broadcast(SyncCompleted, .totalBytes = sync->bytesIndexed);
    }
}

CelComposable(SyncMonitor, SyncState *, sync) {
    cel_subscribe(SyncCompleted, done) {
        cel_mutate(sync) { this->completedBytes = done->totalBytes; }
    }
    if (Cel.State.watch(sync) != NULL && sync->active != 0u) {
        cel_task(SyncWorkerTask, sync);
    }
}
```

---

## CMake Integration & Build Options

Consume CELS via `FetchContent` (using `GIT_TAG dev-1.0.0` for this preview release) or an installed `find_package(Cels CONFIG REQUIRED)` package and link `Cel::Cels`:

```cmake
include(FetchContent)
FetchContent_Declare(
    cels
    GIT_REPOSITORY https://github.com/jackblitz/cels.git
    GIT_TAG        dev-1.0.0
)
FetchContent_MakeAvailable(cels)

target_link_libraries(my_app PRIVATE Cel::Cels)
```

| Option / Macro | Default | Description |
| :--- | :---: | :--- |
| `CELS_ENABLE_THREADS` | `ON` | Multi-session `CelEngine` worker threads, mutexes, and cross-thread broadcast queues. |
| `CELS_ENABLE_TASKS` | `ON` | Stackful `CelTask` cooperative coroutines (`cel_wait`, `cel_yield`, `cel_await`). |
| `CELS_NO_SERVICE_DSL` | unset | Define before `#include <cels/cels.h>` when an embedding framework supplies an extended `Cel` service table atop `CelsApiV1()`. |

Setting `-DCELS_ENABLE_THREADS=OFF -DCELS_ENABLE_TASKS=OFF` compiles a zero-syscall freestanding ISO C99 slot-table and ergonomics kernel with zero OS thread or fiber dependencies.

```sh
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug
ctest --test-dir build/debug --output-on-failure

cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
```

---

## Documentation & License

- [Documentation Roadmap](docs/README.md) — Developer guides, systems architecture deep-dives, and the 4-Zone API reference.
- [API Cheat Sheet](docs/reference/api-cheat-sheet.md) — Complete lookup table of `cels 1.0` declarations, services, directives, and lifecycle clauses.
- [C99 Coding Standards](docs/reference/coding-standards-c99.md) — ISO C99 language conventions, `< 500`-line file budgets, and memory lifetime rules.

Licensed under the [Apache License, Version 2.0](LICENSE).
