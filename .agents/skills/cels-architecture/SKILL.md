---
name: cels-architecture
description: Provide technical guidance on CELS 1.0 architectural principles, the 4-Zone Lexical Scoping Grammar, ~2 KiB CelSession arenas, CelComposition/CelComposable decomposition, cel_key branch identity, and CelProvider ambient context.
license: Apache-2.0
compatibility: ISO C99 (-std=c99), CMake 3.20+, GCC/Clang (including clang-cl)
metadata:
  author: CELS Authors
  version: "1.0.0"
  last-updated: '2026-12-08'
  category: architecture
  keywords:
    - architecture
    - 4-zone-grammar
    - CelSession
    - CelEngine
    - CelComposition
    - CelComposable
    - cel_key
    - CelContext
    - CelProvider
    - slot-table
    - C99
---

# CELS 1.0 Architectural Guide: 4-Zone Grammar, Sessions & Trees

CELS (**C**omposition, **E**valuation, **L**ifecycle, **S**tate) is a declarative reactive composition and C99 ergonomics library. It evaluates hierarchical trees of C99 functions against a cache-aligned gap-buffer slot table, skipping clean subtrees in $O(1)$ with zero runtime `malloc` or `free` calls during recomposition.

---

## 1. The 4-Zone Lexical Scoping & Prefix Grammar

Because ISO C99 has a flat global identifier namespace, every symbol in CELS belongs to one of four unambiguous lexical zones:

| Zone | Lexical Pattern | Prefix Rule | Allowed Scope | Examples |
| :---: | :--- | :--- | :--- | :--- |
| **Zone 1** | `CelPascalCase` *(enums/macros: `CEL_SCREAMING_SNAKE`)* | **Always `Cel` / `CEL_`** | File/type decls, value ctors & arena blocks | `CelData`, `CelInit`, `CelComposition`, `CelComposable`, `CelLifecycle`, `CelContext`, `CelProvider`, `CelTask`, `CelArena`, `CelRetain`, `CelSlabArena`, `CelStr`, `CelBytes`, `CEL_ID`, `CEL_DEFINE_HANDLE` |
| **Zone 2** | `Cel.<Domain>.<camelCase>` *(+ `CelError`, `CelMemory`, `CelString`, `CelSchema`)* | **Always `Cel`** | Any expression | `Cel.State.watch(ptr)`, `Cel.Session.{create, drop, attachRoot, step, invalidateAll, visitStates, hydrateState, setMigrateHook}`, `Cel.Engine.{create, drop, mainSession, spawnSession, broadcast, step, requestQuit}`, `CelString.format`, `CelMemory.create`, `CelError.report`, `Cel.SlotPool.resolve` |
| **Zone 3** | `cel_snake_case` | **Always `cel_`** | Inside function bodies | `cel_auto`, `cel_schema`, `cel_source_here`, `cel_state`, `cel_remember`, `cel_mutate`, `cel_key`, `cel_context`, `cel_lifecycle`, `cel_signal`, `cel_connect`, `cel_broadcast`, `cel_subscribe`, `cel_task`, `cel_run`, `cel_cancel`, `cel_wait`, `cel_yield`, `cel_await`, `cel_transition`, `cel_has`, `cel_stage_set` |
| **Zone 4** | `camelCase` lifecycle clauses | **Unprefixed** *(Scoped ONLY)* | **Only** inside `CelComposable`, `CelComposition`, or `CelLifecycle` | `onAttach`, `onEnter`, `onExit(childCount)`, `onDetach` *(validated against active scope; never collides with `<stdlib.h>` `exit(0)`)* |

---

## 2. Three-Tier Runtime Hierarchy

```
+-----------------------------------------------------------------------+
|  CelEngine (Optional Multi-Session Supervisor & Thread-Safe Bus)      |
|  - Supervises mainSession + background worker sessions                |
|  - Routes lock-safe cel_broadcast <-> cel_subscribe ring              |
|                                                                       |
|  +-----------------------------------------------------------------+  |
|  |  Tier 1: CelSession (~2 KiB stack-safe control block)           |  |
|  |  - Carves groups, slots, stateCells & dataArena from CelMem     |  |
|  |  - Steps deterministically via Cel.Session.step(&session, dtMs) |  |
|  |                                                                 |  |
|  |  +-----------------------------------------------------------+  |  |
|  |  |  Tier 2: CelComposition (Attached via attachRoot)         |  |  |
|  |  |  - Top-level subtree root; owns top-level cel_state       |  |  |
|  |  |  - Provides ambient CelContext via CelProvider            |  |  |
|  |  |                                                           |  |  |
|  |  |  +-----------------------------------------------------+  |  |  |
|  |  |  |  Tier 3: CelComposable (0..4 memoized parameters)   |  |  |  |
|  |  |  |  - Skips in O(1) when args & watched state match    |  |  |  |
|  |  |  |  - Subscribes narrowly via Cel.State.watch(ptr)     |  |  |  |
|  |  |  |  - Keys conditional branches with cel_key(CEL_ID()) |  |  |  |
|  |  |  +-----------------------------------------------------+  |  |  |
|  |  +-----------------------------------------------------------+  |  |
|  +-----------------------------------------------------------------+  |
+-----------------------------------------------------------------------+
```

### Tier 1: `CelSession` & Workload Capacity Profiles

`sizeof(CelSession)` is **~2 KiB** (`<= 4096` bytes enforced by `CEL_STATIC_ASSERT`), making `cel_auto CelSession session = {0};` safe on any stack. All variable-capacity tables (`groups`, `reorderScratch`, `slots`, `dataArena`, `stateCells`, `cleanups`, `eventQueue`, `transactionBatches[2]`) are carved from `CelMem` (or a caller-supplied 64B-aligned static buffer via `.slab = buf, .slabBytes = sizeof(buf)`):

| `CelSessionProfile` | Budget | Max Groups | Max States | Best Used For |
| :--- | ---: | ---: | ---: | :--- |
| `CEL_PROFILE_MICRO_16K` | 16 KiB | 32 | 8 | Embedded MCUs, micro-dialogs, zero-syscall static slabs |
| `CEL_PROFILE_TUI_256K` | 256 KiB | 512 | 128 | Terminal UIs, CLI dashboards, secondary worker sessions |
| `CEL_PROFILE_APP_1M` *(Default)* | 1 MiB | 2,048 | 512 | Standard desktop tools & multi-panel interfaces |
| `CEL_PROFILE_GAME_8M` | 8 MiB | 8,192 | 2,048 | Large game scenes, studio inspectors & deep hierarchies |

### Tier 2: `CelComposition` (Root Entry Points)

Root compositions attach to a session with a `CelId` key and an optional `userData` instance pointer:

```c
/* Zero-parameter root composition */
CelComposition(WorkspaceRoot) {
    WorkspaceState *ws = cel_state(WorkspaceState);
    WorkspaceView(ws);
}

/* Typed instance-pointer root composition */
CelComposition(ViewportRoot, const ViewportConfig *, cfg) {
    if (cfg != NULL) {
        ViewportCanvas(cfg->cameraIndex);
    }
}

/* Attachment: */
Cel.Session.attachRoot(&session, CEL_ID("Workspace"), WorkspaceRoot, NULL);
Cel.Session.attachRoot(&session, CEL_ID("Viewport0"), ViewportRoot, &vp0Config);
```

### Tier 3: `CelComposable`, `cel_key` & `CelProvider`

1. **Automatic Parameter Memoization (`0..4` Args)**: `CelComposable` packs its arguments into a zero-padded struct and compares against the cached slot bytes with `memcmp`. If arguments and watched state are unchanged, the entire subtree skips in $O(1)$.
2. **Branch Identity (`cel_key`)**: Always wrap mutually exclusive `if / else` or `switch` structural branches and dynamic list items in `cel_key(...)` so inactive branches prune cleanly without colliding positional slot offsets:
   ```c
   if (panel->expanded) {
       cel_key(CEL_ID("Panel_Expanded"))  { DetailedInspector(panel); }
   } else {
       cel_key(CEL_ID("Panel_Collapsed")) { CompactSummary(panel); }
   }
   ```
3. **Slot-Pinned Ambient Context (`CelContext` / `CelProvider` / `cel_context`)**: Provide subtree configuration without prop-drilling. Values are copied into pinned slot memory (never dangling stack pointers) and automatically invalidate descendants when modified:
   ```c
   CelContext(ThemeContext,
       (uint32_t, accentHex, 0x3B82F6u),
       (bool,     darkMode,  true)
   );

   CelComposable(ThemedBadge, CelStr, label) {
       const ThemeContext *theme = cel_context(ThemeContext);
       const uint32_t color = (theme != NULL) ? theme->accentHex : 0xFFFFFFu;
       (void)label; (void)color;
   }

   CelComposition(AppRoot) {
       CelProvider(ThemeContext, .accentHex = 0x10B981u, .darkMode = true) {
           ThemedBadge(CelStr("ONLINE"));
       }
   }
   ```

---

## 3. Decomposition Decision Matrix

| Question | Choose | Canonical API |
| :--- | :--- | :--- |
| Needs an isolated thread, independent tick rate, or separate memory budget? | **Session** | `Cel.Session.create` or `Cel.Engine.spawnSession` |
| Top-level window, screen, or independently attached root tree? | **Composition** | `CelComposition(Name)` + `Cel.Session.attachRoot` |
| Reusable UI widget, panel, row, or structural node? | **Composable** | `CelComposable(Name, ...)` |
| Subtree-wide theme, locale, or service handle without prop-drilling? | **Context** | `CelContext` + `CelProvider` + `cel_context(T)` |
| Shared reactive model driving UI updates? | **Hoisted State** | `cel_state(T)` + `Cel.State.watch(ptr)` + `cel_mutate(ptr)` |
| Private per-node cache or handle across frames? | **Slot Memory** | `cel_remember(T, init[, onDestroy])` |

---

## 4. Core Architectural Invariants

1. **Unidirectional Data Flow (UDF)**: Props, hoisted `const T *` state pointers (`Cel.State.watch(ptr)`), and `CelProvider` values flow **down**; intra-session `cel_signal` $\rightarrow$ `cel_connect` flows **up** in 0 frames; thread-safe `cel_broadcast` $\rightarrow$ `cel_subscribe` flows **across** sessions and threads.
2. **Narrowest Leaf Subscription**: `cel_state(T)` returns the `frontBuffer` pointer **without** subscribing the owner. Call `Cel.State.watch(ptr)` only in the leaf composables that actually read `ptr` so ancestor containers do not re-evaluate needlessly.
3. **Pure Render Evaluation**: Never call `cel_mutate` unconditionally inside a `CelComposition` or `CelComposable` body, and never `return` early out of a `cel_key` or `CelProvider` block (exit naturally or with `break;`).
4. **Actor-Isolated Sessions**: Never mutate another session's `cel_state` across threads. Publish messages via `cel_broadcast` and let each session mutate its own state inside `cel_subscribe`.
