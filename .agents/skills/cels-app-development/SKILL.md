---
name: cels-app-development
description: Provide technical guidance for CELS 1.0 application and library integration. Use when creating CELS C99 applications, linking Cel::Cels in CMake, using C99 ergonomics (CelData, CelArena, CelString, CelSlotPool, CelError), configuring freestanding builds, or writing C++20 private SDK bridges with <cels/cels.hpp>.
license: Apache-2.0
compatibility: ISO C99 (-std=c99), CMake 3.20+, GCC/Clang (including clang-cl)
metadata:
  author: CELS Authors
  version: "1.0.0"
  last-updated: '2026-12-08'
  category: application-development
  keywords:
    - application
    - cmake
    - Cel::Cels
    - CelData
    - CelArena
    - CelString
    - CelError
    - CelSession
    - CelEngine
    - C99
    - C++20
---

# CELS 1.0 Application & C99 Ergonomics Guide

CELS 1.0 ships as a self-contained, zero-dependency static ISO C99 library behind `#include <cels/cels.h>` and the `Cel::Cels` CMake target. Applications compile as standard C99 executables (`main(void)`) with zero dynamic-library splitter macros and zero OS headers leaked into public includes.

---

## 1. CMake Integration & Build Options

Link `Cel::Cels` via `FetchContent` or an installed `find_package(Cels CONFIG REQUIRED)` package:

```cmake
cmake_minimum_required(VERSION 3.20)
project(my_cels_app LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

include(FetchContent)
FetchContent_Declare(
    cels
    GIT_REPOSITORY https://github.com/jackblitz/cels.git
    GIT_TAG        dev-1.0.0
)
FetchContent_MakeAvailable(cels)

add_executable(my_app
    src/main.c
    src/dashboard_ui.c
)
target_compile_options(my_app PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_link_libraries(my_app PRIVATE Cel::Cels)
```

### Feature Toggles & Freestanding Mode

| Option / Macro | Default | Purpose |
| :--- | :---: | :--- |
| `CELS_ENABLE_THREADS` | `ON` | Enables multi-session `CelEngine` worker threads, `CelMutex`, and cross-thread broadcast queues. |
| `CELS_ENABLE_TASKS` | `ON` | Enables stackful `CelTask` cooperative coroutines (`cel_wait`, `cel_yield`, `cel_await`). |
| `CELS_NO_SERVICE_DSL` | unset | Define before `#include <cels/cels.h>` when an embedding framework provides an extended `Cel` table atop `CelsApiV1()`. |

Configuring `-DCELS_ENABLE_THREADS=OFF -DCELS_ENABLE_TASKS=OFF` builds a pure freestanding ANSI C99 slot-table and ergonomics kernel with zero OS thread, fiber, or math-library dependencies.

---

## 2. Everyday C99 Ergonomics Pillars

### 2.1 `CelData`, `CelInit` & `cel_schema`

Declare structs, default values, and runtime reflection metadata (`CelStructSchema`) in one place. `CelInit` applies declared defaults while preserving explicit `0`, `0.0f`, and `false` overrides:

```c
#include <cels/cels.h>

CelData(ServerConfig,
    (CelStr,   host,       { "127.0.0.1", 9u }),
    (uint32_t, port,       8080u),
    (uint32_t, maxRetries, 3u),
    (bool,     useTls,     true)
);

/* Zero-field trigger structs are also first-class CelData declarations: */
CelData(ReloadRequestedSignal);

void InspectConfig(void) {
    const ServerConfig prod  = CelInit(ServerConfig);
    const ServerConfig local = CelInit(ServerConfig, .maxRetries = 0u, .useTls = false);
    const CelStructSchema *schema = cel_schema(ServerConfig);
    (void)prod; (void)local; (void)schema;
}
```

### 2.2 Scoped Bump Arenas (`CelArena`, `CelRetain`, `CelSlabArena`) & `CelString.format`

- `CelString.format(...)` formats text into a 256 KiB thread-local scratch ring with zero arena parameters.
- `CelArena { ... }` opens a scoped bump arena that unwinds automatically on `}` or early `return` via `CEL_CLEANUP` (poisoning reclaimed bytes with `0xDD` in `Debug`).
- `CelRetain { ... }` routes surviving output allocations into the caller's enclosing arena.
- `CelSlabArena(CEL_KB(16)) { ... }` carves a 64B-aligned fixed stack buffer with zero OS syscalls.
- `CelMemory` (`CelMem`) manages explicit long-lived subsystem caches (`CelMemory.create()`, `CelMemory.clear(&mem)`, `CelMemory.drop(&mem)`, or `cel_auto CelMem`).

```c
CelResult BuildEndpointBanner(ServerConfig cfg, CelStr *outBanner) {
    if (cfg.port == 0u) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "app.net", cel_source_here(), "Server port must be non-zero");
    }

    CelArena {
        uint8_t *scratch = CelAllocArray(uint8_t, 1024u);
        if (scratch == NULL) {
            return CEL_ERR_OUT_OF_MEMORY; /* Safe: CelArena rewinds automatically */
        }

        CelRetain {
            *outBanner = CelString.retain(CelString.format(
                "%s://%.*s:%u", cfg.useTls ? "tls" : "tcp", CEL_STR_FMT(cfg.host), cfg.port));
            return CEL_OK; /* scratch freed; *outBanner survives in caller's arena */
        }
    }
    return CEL_OK;
}
```

### 2.3 Generational Handles (`CEL_DEFINE_HANDLE` & `CelSlotPool`)

Eliminate dangling pointers with 64-bit `{ id, generation }` handles and $O(1)$ `CelSlotPool` storage:

```c
CEL_DEFINE_HANDLE(ServerHandle)

void ManageEndpoints(ServerConfig cfg) {
    CelArena {
        CelSlotPool pool = {0};
        (void)CelPoolInit(&pool, NULL, ServerConfig, 64u);

        const ServerHandle h = CelPoolAdd(&pool, ServerHandle, ServerConfig, &cfg);
        const ServerConfig *live = CelPoolGet(&pool, ServerHandle, ServerConfig, h);
        (void)live;

        (void)CelPoolFree(&pool, ServerHandle, h); /* Bumps generation; stale lookups return NULL */
    }
}
```

---

## 3. Application Entry Points & Top-Down File Structure

Every composable `.c` file must follow **Top-Down Reading Order** and stay strictly **under 500 lines**:
1. **Static Forward Declarations** at the top.
2. **Public Root `CelComposition` (and `main`)** first.
3. **Mid-Level Section `CelComposable`s** next.
4. **Leaf Helpers & `CelTask` Definitions** at the bottom.

### Single-Session vs. Multi-Session Engine Loop

Use `cel_auto CelSession` for single-threaded tools or embedded views, and `cel_auto CelEngine` when supervising worker sessions or cross-thread broadcasts:

```c
#include <cels/cels.h>
#include <stdio.h>

CelData(AppState,
    (int32_t, ticks, 0),
    (bool,    running, true)
);
CelData(TickSignal, (int32_t, delta, 1));

CelComposable(StatusRow, const AppState *, st);

CelComposition(AppRoot) {
    AppState *st = cel_state(AppState);

    cel_connect(TickSignal, sig) {
        cel_mutate(st) { this->ticks += sig->delta; }
    }

    StatusRow(st);
}

int main(void) {
    cel_auto CelEngine engine = {0};
    if (Cel.Engine.create(&engine, .profile = CEL_PROFILE_TUI_256K) != CEL_OK) {
        CelError.print();
        return 1;
    }

    CelSession *mainSess = Cel.Engine.mainSession(&engine);
    Cel.Session.attachRoot(mainSess, CEL_ID("AppRoot"), AppRoot, NULL);

    for (uint32_t frame = 0u; frame < 60u && !Cel.Engine.shouldQuit(&engine); ++frame) {
        Cel.Engine.step(&engine, 16.0f);
    }
    return 0; /* cel_auto drops engine and runs all LIFO onDetach hooks */
}

CelComposable(StatusRow, const AppState *, st) {
    if (Cel.State.watch(st) == NULL) { return; }
    const CelStr line = CelString.format("Tick: %d", st->ticks);
    printf("%.*s\n", CEL_STR_FMT(line));
}
```

---

## 4. Pure In-Memory Hooks for External Hot-Reload Hosts

CELS 1.0 contains zero `.dll`/`.so` loader code. External game or studio hosts orchestrate module reloads using four pure in-memory `Cel.Session` primitives:

1. **`Cel.Session.attachRoot(&session, rootId, newRootFn, userData)`**: Rebinds an already-mounted root key in place without resetting state.
2. **`Cel.Session.invalidateAll(&session)`**: Marks all mounted groups dirty while keeping `FRESH_MOUNT` cleared so lifecycle callback pointers refresh non-destructively.
3. **`Cel.Session.visitStates(&session, visitor, userData)` & `Cel.Session.hydrateState(&session, pathKey, typeId, payload)`**: Snapshot and restore state cells through validated double-buffered staging.
4. **Automatic `CelSchema` Migration + `Cel.Session.setMigrateHook(&session, hook, userData)`**: Resized `CelData` state structs automatically seed new field defaults and copy unchanged non-pointer fields by `(name, kind, size)`.

---

## 5. Optional C++20 Private-Bridge Overlay (`<cels/cels.hpp>`)

When wrapping C++-native third-party SDKs inside strictly `PRIVATE` `src/*_bridge.cpp` adapters compiled with `-std=c++20 -fno-exceptions -fno-rtti`, include `<cels/cels.hpp>` for zero-ABI-change RAII wrappers:

```cpp
#include <cels/cels.hpp>

void RunBridgeStep(CelSession *session, AppState *liveState) {
    cels::Arena scratch;
    const CelStr tag = CelString.retain(CelString.format("bridge-v%s", CelsGetVersionString()));
    (void)tag;

    cels::mutate(liveState, [](AppState &next) {
        next.ticks += 1;
    });
    (void)Cel.Session.step(session, 16.0f);
}
```

---

## 6. Verification Checklist

- Build and run tests in **both `Debug` and `Release`** (keeping `#ifdef NDEBUG #undef NDEBUG #endif` at the top of every test `.c`/`.cpp` file).
- Enforce `-std=c99 -Wall -Wextra -Wpedantic -Werror` and run `cmake -DREPO_ROOT=. -P cmake/check_line_limits.cmake` so every source/header file stays strictly `< 500` lines.
