# 01. Getting Started with CELS 1.0

Welcome to **CELS 1.0** (**C**omposition, **E**valuation, **L**ifecycle, and **S**tate) — a zero-dependency declarative reactive composition and language-ergonomics library for strict ISO C99 (`-std=c99 -Wall -Wextra -Wpedantic -Werror`).

In this guide, you will configure a standalone C99 CMake project linking `Cel::Cels`, declare a `CelData` state struct, build a reactive `CelComposition` tree, and step it deterministically from a standard C99 `main(void)`.

---

## 1. Project Layout

A CELS 1.0 application compiles directly into a normal C99 executable—no custom dynamic-library splitters, no code generators, and no OS headers leaked into your application headers:

```text
my_cels_app/
├── CMakeLists.txt
└── src/
    ├── counter_state.h   # Pure CelData state & signal contracts
    └── main.c            # Root CelComposition, leaf CelComposable & main()
```

---

## 2. Step 1: Configure `CMakeLists.txt`

Fetch CELS via CMake `FetchContent` (or locate an installed package with `find_package(Cels CONFIG REQUIRED)`) and link `Cel::Cels`:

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

add_executable(my_cels_app src/main.c)
target_include_directories(my_cels_app PRIVATE src)
target_compile_options(my_cels_app PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_link_libraries(my_cels_app PRIVATE Cel::Cels)
```

---

## 3. Step 2: Declare Data & Signal Contracts (`src/counter_state.h`)

`CelData` emits a `typedef struct`, authored default values, and a `CelStructSchema` reflection table (`cel_schema(T)`) in a single declaration:

```c
#ifndef COUNTER_STATE_H
#define COUNTER_STATE_H

#include <cels/cels.h>

CelData(CounterState,
    (int32_t, count, 0),
    (int32_t, limit, 10)
);

CelData(AddCountSignal,
    (int32_t, delta, 1)
);

#endif /* COUNTER_STATE_H */
```

---

## 4. Step 3: Write the Composition & `main(void)` (`src/main.c`)

Follow **Top-Down Reading Order**: static forward declarations first, the root `CelComposition` and `main` at the top, and leaf `CelComposable` functions below:

```c
#include <cels/cels.h>
#include <stdio.h>
#include "counter_state.h"

/* Section 1 — Forward Declarations */
CelComposable(InputTrigger, int32_t, pendingDelta);
CelComposable(CounterReadout, const CounterState *, st);

/* Section 2 — Root Composition & Entry Point */
CelComposition(CounterApp, const int32_t *, pendingDelta) {
    /* Automatically seeded from CounterState's CelData defaults (count=0, limit=10) */
    CounterState *st = cel_state(CounterState);

    /* Intra-session signal handler: converges in the exact same step! */
    cel_connect(AddCountSignal, sig) {
        cel_mutate(st) {
            this->count += sig->delta;
        }
    }

    InputTrigger(pendingDelta != NULL ? *pendingDelta : 0);
    CounterReadout(st);
}

int main(void) {
    /* ~2 KiB stack-safe session control struct; cel_auto drops cleanly on return */
    cel_auto CelSession session = {0};
    int32_t pendingDelta = 5;

    if (Cel.Session.create(&session, .profile = CEL_PROFILE_TUI_256K) != CEL_OK) {
        CelError.print();
        return 1;
    }

    Cel.Session.attachRoot(&session, CEL_ID("CounterApp"), CounterApp, &pendingDelta);

    /* Step 1: InputTrigger emits AddCountSignal(.delta = 5) -> cel_mutate -> CounterReadout prints */
    Cel.Session.step(&session, 16.0f);

    /* Step 2: No state changed -> CounterReadout skips in O(1)! */
    pendingDelta = 0;
    Cel.Session.step(&session, 16.0f);

    return 0;
}

/* Section 3 — Leaf Composables */
CelComposable(InputTrigger, int32_t, pendingDelta) {
    if (pendingDelta != 0) {
        cel_signal(AddCountSignal, .delta = pendingDelta);
    }
}

CelComposable(CounterReadout, const CounterState *, st) {
    /* Subscribes ONLY CounterReadout (not CounterApp) to mutations on st */
    if (Cel.State.watch(st) == NULL) {
        return;
    }

    /* Zero-arena formatting backed by CELS's 256 KiB thread-local scratch ring */
    const CelStr line = CelString.format("Counter: %d / %d", st->count, st->limit);
    printf("%.*s\n", CEL_STR_FMT(line));
}
```

---

## 5. Build and Run

Configure and build in both `Debug` and `Release`:

```sh
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug
./build/debug/my_cels_app
```

Expected output:

```text
Counter: 5 / 10
```

Notice what happened across the two `Cel.Session.step(&session, 16.0f)` calls:
1. During **Step 1**, `InputTrigger(5)` emitted `AddCountSignal`, `CounterApp`'s `cel_connect` block mutated `st->count` to `5`, and CELS converged within the **same step** so `CounterReadout` printed `Counter: 5 / 10`.
2. During **Step 2**, `pendingDelta` became `0`. `CounterReadout`'s pointer argument `st` and watched `CounterState` were unchanged, so CELS bypassed `CounterReadout` in $O(1)$ without re-printing.
3. On `return 0;`, `cel_auto` automatically called `Cel.Session.drop(&session)`, releasing the session's `CelMem` arena cleanly.

---

## 6. Choosing `CelSession` vs. `CelEngine`

| Runtime Root | Stack Footprint | When to Use |
| :--- | :--- | :--- |
| **`CelSession`** (`Cel.Session.*`) | ~2 KiB | Single-threaded CLI/TUI tools, embedded views, unit tests, or custom host loops driving one tree. |
| **`CelEngine`** (`Cel.Engine.*`) | ~4 KiB | Multi-session apps supervising a `mainSession` plus background worker sessions and thread-safe `cel_broadcast` queues. |

---

## Next Steps

- Continue to [02. Compositions and the Tree Hierarchy](02-compositions-and-tree.md) to structure multi-file component trees, key conditional branches with `cel_key`, and inject subtree data with `CelProvider`.
