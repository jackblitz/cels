# ISO C99 Coding Standards & Architectural Conventions

> **Scope**: Authoritative ISO C99 language, memory, 4-Zone API grammar, reactivity, and verification standards for **CELS 1.0** (`#include <cels/cels.h>`, `Cel::Cels`) and consumer applications.

---

## 1. Compiler Toolchain, Portability & File Hygiene

### 1.1 Strict ISO C99 & Warning Flags
- **Language Standard**: Strict **ISO/IEC 9899:1999 (C99)** compiled with **GCC** or **Clang** (including `clang-cl` on Windows, Apple Clang on macOS, and GCC/Clang on Linux/BSD/WASM) so `CEL_CLEANUP(fn)` provides deterministic lexical unwind on `}` or early `return`.
- **CMake Target Properties**: `C_STANDARD 99`, `C_STANDARD_REQUIRED ON`, `C_EXTENSIONS OFF`.
- **Mandatory Compiler Flags**: `-std=c99 -Wall -Wextra -Wpedantic -Werror -Wno-unused-parameter`.
- **Canonical Primitive Types**:
  - `<stdint.h>` fixed-width integers (`uint8_t`, `uint16_t`, `uint32_t`, `uint64_t`, `int32_t`, `int64_t`) for ABI structs, handles, bitmasks, and state cells.
  - `<stddef.h>` for `size_t`, `uintptr_t`, and `ptrdiff_t`.
  - `<stdbool.h>` for `bool`, `true`, and `false`.
- **`const`-by-Default Local Bindings**: Mark local variables `const` unless mutated.

### 1.2 Public Header Purity (`include/cels/`)
1. **Zero Public OS or Vendor Headers**: Public headers under `include/` must **never** `#include <windows.h>`, `<pthread.h>`, `<dlfcn.h>`, `<unistd.h>`, `<malloc.h>`, `<ucontext.h>`, or third-party vendor headers. OS threading and fiber primitives live strictly inside `src/platform/` behind opaque 64B-aligned structs (`CelMutex`, `CelThread`, `CelFiber`).
2. **Encapsulated Compiler Attributes**: Never write raw `__attribute__((...))` or `__thread` in public headers outside `<cels/base/platform.h>` (`CEL_ALIGN16`, `CEL_ALIGN64`, `CEL_CLEANUP`, `CEL_THREAD_LOCAL`, `CEL_INLINE`, `CEL_UNUSED`, `CEL_PRINTF_FMT`, `CEL_STATIC_ASSERT`).
3. **Zero GNU `##__VA_ARGS__`**: Comma-elision via `##__VA_ARGS__` fails `-std=c99 -Wpedantic -Werror`. Dispatch variadic arities via `CEL_PP_HAS_COMMA` and trailing-sentinel pickers.
4. **Dual C99 + C++20 Bridge Compatibility**: Wrap every public `.h` header in `#ifdef __cplusplus extern "C" { #endif`, construct struct literals via `CEL_LITERAL(Type, ...)`, cast `void *` explicitly inside `CEL_INLINE` functions, and avoid C++ keywords (`new`, `class`, `template`, `namespace`, `this`) in public prototypes so private `src/*_bridge.cpp` SDK adapters compile cleanly under `-std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Wpedantic -Werror`.

### 1.3 Strict `< 500`-Line File Cap & Domain Naming
- **Hard Ceiling**: Every `.h`, `.hpp`, `.c`, and `.cpp` file must stay **strictly under 500 lines** (`<= 499` lines, enforced by `cmake/check_line_limits.cmake`). Proactively split growing modules around 350–400 lines.
- **Concrete Domain Names Only**: Split files by single concrete domain responsibility (`session_reconcile.c`, `state_registry.c`, `event_queue.c`, `transaction_batch.c`). Grab-bag filenames (`utils.c`, `helpers.c`, `common.c`, `misc.c`) are prohibited.

### 1.4 Top-Down Reading Order in Composable `.c` Files
Organize every composable `.c` file top-to-bottom from highest-level composition to smallest leaf helper:
1. Static forward declarations.
2. Public root `CelComposition` / entry `CelComposable`.
3. Mid-level section functions.
4. Leaf widgets and `CelTask` definitions at the bottom.

---

## 2. Struct Layout, Alignment & Padding Discipline

1. **Matching Tag & Typedef**: Always declare `typedef struct CelFoo { ... } CelFoo;` and refer to `CelFoo` thereafter.
2. **Descending Alignment Order**: Order struct fields from widest alignment to narrowest (`64-bit / pointers` $\rightarrow$ `32-bit / float` $\rightarrow$ `16-bit` $\rightarrow$ `8-bit / bool`).
3. **Explicit Zeroed Padding**: Never leave implicit compiler padding holes inside ABI structs or `memcmp`-diffed `CelState` models. Add explicit `_pad*` fields and lock sizes with `CEL_STATIC_ASSERT`:

```c
typedef struct CelTransitionState {
    double      startClockMs;  /* 8 B (offset  0) */
    CelEasingFn curve;         /* 8 B (offset  8) */
    float       current;       /* 4 B (offset 16) */
    float       startVal;      /* 4 B (offset 20) */
    float       targetVal;     /* 4 B (offset 24) */
    uint32_t    durationMs;    /* 4 B (offset 28) */
    bool        isInitialized; /* 1 B (offset 32) */
    bool        isSettled;     /* 1 B (offset 33) */
    uint8_t     _pad0[6];      /* 6 B (offset 34) -> exact 40-byte stride */
} CelTransitionState;

CEL_STATIC_ASSERT(sizeof(CelTransitionState) == 40u, cel_transition_state_40);
```

---

## 3. The 4-Zone Lexical Scoping & Prefix Grammar

To prevent collisions with C standard headers (`<stdlib.h>` `exit`, `<signal.h>` `signal`), POSIX headers, and user variables while preserving concise declarative readability, every public identifier belongs to one of four zones:

| Zone | Pattern | Prefix | Scope & Examples |
| :---: | :--- | :---: | :--- |
| **Zone 1** | `CelPascalCase` / `CEL_SCREAMING_SNAKE` | `Cel` / `CEL_` | Types, top-level declarations, scoped arenas & value constructors (`CelData`, `CelInit`, `CelComposition`, `CelComposable`, `CelArena`, `CelRetain`, `CelSlabArena`, `CelStr`, `CEL_ID`). |
| **Zone 2** | `Cel.<Domain>.<op>` & `Cel<Service>.*` | `Cel` | Runtime services (`Cel.State.watch`, `Cel.Session.*`, `Cel.Engine.*`, `Cel.SlotPool.*`, `CelError.*`, `CelMemory.*`, `CelString.*`, `CelSchema.*`). Hot leaf operations use `CEL_INLINE` + `static const` tables for zero indirect-call overhead. |
| **Zone 3** | `cel_snake_case` | `cel_` | Function-body directives (`cel_auto`, `cel_schema`, `cel_source_here`, `cel_state`, `cel_remember`, `cel_mutate`, `cel_key`, `cel_context`, `cel_signal`, `cel_connect`, `cel_broadcast`, `cel_subscribe`, `cel_task`, `cel_run`, `cel_cancel`, `cel_wait`, `cel_yield`, `cel_await`, `cel_transition`, `cel_has`, `cel_stage_*`). |
| **Zone 4** | `camelCase` clauses | Unprefixed | Strictly scoped lifecycle clauses (`onAttach`, `onEnter`, `onExit(n)`, `onDetach`), validated at runtime against the active lifecycle context. |

---

## 4. Memory Ownership, Arenas & Slice Conventions

1. **No Raw `malloc` / `free` in Application or Recomposition Paths**:
   - Format transient strings via `CelString.format(...)` (256 KiB TLS scratch ring, zero arena arguments).
   - Open `CelArena { ... }` for temporary allocations (`CelAlloc`, `CelAllocArray`, `CelString.retain`); plain early `return` unwinds `CelArena` automatically via `CEL_CLEANUP` (and poisons freed bytes with `0xDD` in `Debug`).
   - Wrap surviving outputs inside `CelRetain { ... }` to promote them into the caller's outer arena without copying.
   - Use `CelSlabArena(CEL_KB(16)) { ... }` for zero-syscall 64B-aligned fixed stack arenas, and explicit `CelMem` (`CelMemory.create` / `clear` / `drop` or `cel_auto CelMem`) for long-lived subsystem caches.
2. **Scoped Arenas vs. Declarative Tree Blocks**:
   - Early `return` is **safe** inside `CelArena`, `CelRetain`, `CelSlabArena`, and functions holding `cel_auto` handles.
   - Early `return` is **forbidden** inside 2-loop declarative tree blocks (`cel_key { ... }`, `CelProvider { ... }`, `cel_mutate { ... }`); exit those blocks naturally at `}` or with `break;`.
3. **Value Slices Over Loose `(ptr, len)` Pairs**:
   - Pass `CelStr` and `CelBytes` value structs across APIs; convert to NUL-terminated `char *` via `CelString.toCstr(slice)` only at libc/OS boundaries.
4. **`NULL`- and `{0}`-Safe Drop Functions**:
   - Every `drop` or destructor function (`Cel.Session.drop`, `Cel.Engine.drop`, `CelMemory.drop`) must treat `NULL` and `{0}` zero-initialized structs as safe no-ops.

---

## 5. Zero Silent Fallbacks, Reactivity Invariants & Verification

### 5.1 Zero Silent Fallbacks & Boundary-Only Defaults
- Fallible operations return `CelResult` (`CEL_OK == 0` — always check `if (res != CEL_OK)`) and record an actionable diagnostic via `CelError.report(..., cel_source_here(), ...)`. Never fabricate `CEL_OK` or silently fall back when given invalid arguments, schema mismatches, or exhausted capacity.
- Apply defaults **once** at the authoring boundary (`CelData` + `CelInit(Type, .field = 0)`), preserving valid authored `0`, `0.0f`, and `false` values verbatim.

### 5.2 Four Core Reactivity Invariants
1. **Key Mutually Exclusive Structural Branches (`cel_key`)**: Always wrap `if / else` and `switch` child subtrees in `cel_key(CEL_ID(...))` so inactive branches prune cleanly without slot-offset collisions.
2. **Never Call `cel_mutate` Unconditionally During Render**: Call `cel_mutate(ptr)` only inside `cel_connect`, `cel_subscribe`, `CelTask`, `onAttach`, or host callbacks.
3. **Subscribe at the Narrowest Reader (`Cel.State.watch(ptr)`)**: Hoist `cel_state(T)` at the common owner and call `Cel.State.watch(ptr)` only inside leaf composables that read `*ptr`.
4. **Actor-Isolated Sessions**: Never mutate a `CelSession`'s state from another thread; communicate across threads exclusively via `cel_broadcast` $\leftrightarrow$ `cel_subscribe` and double-buffered `CelTransactionBatch` swaps.

### 5.3 Mandatory Dual-Config (`Debug` + `Release`) Verification
- Every change touching memory, struct layout, slot tables, fibers, or threading must compile cleanly with `-Werror` and pass CTest in **both `Debug` and `Release`**.
- Keep assertions active in `Release` across all test files by placing `#ifdef NDEBUG #undef NDEBUG #endif` before `#include <assert.h>` at line 1 of every test translation unit.
