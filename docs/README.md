# CELS Documentation Roadmap

Welcome to the documentation for **CELS 1.0** (**C**omposition, **E**valuation, **L**ifecycle, and **S**tate) — a zero-dependency declarative reactive composition and language-ergonomics library for strict ISO C99 (`#include <cels/cels.h>`, CMake target `Cel::Cels`).

This documentation is organized into three tiers:

```
                              ┌───────────────────────────┐
                              │     ROOT README.md        │
                              │   (Overview & Quickstart) │
                              └─────────────┬─────────────┘
                                            │
               ┌────────────────────────────┼────────────────────────────┐
               ▼                            ▼                            ▼
     ┌───────────────────┐        ┌───────────────────┐        ┌───────────────────┐
     │   docs/guides/    │        │ docs/architecture/│        │  docs/reference/  │
     │  "How do I build  │        │ "How does this    │        │  "What is the     │
     │   applications?"  │        │  actually work?"  │        │   exact API?"     │
     └───────────────────┘        └───────────────────┘        └───────────────────┘
```

---

## 1. Developer Guides (`docs/guides/`)

Practical, code-first guides taking you from a blank C99 file to multi-session reactive applications.

| Guide | Description | Key Concepts |
| :--- | :--- | :--- |
| **[01-getting-started.md](guides/01-getting-started.md)** | Configure CMake, link `Cel::Cels`, and run your first reactive tree. | `FetchContent`, `Cel::Cels`, `cel_auto CelSession`, `Cel.Session.step`. |
| **[02-compositions-and-tree.md](guides/02-compositions-and-tree.md)** | Structure hierarchical trees, pass memoized props, and key branches. | `CelComposition`, `CelComposable`, `cel_key`, `CelContext` / `CelProvider`, Top-Down order. |
| **[03-reactive-state.md](guides/03-reactive-state.md)** | Master double-buffered State Hoisting and narrow leaf subscriptions. | `CelData`, `cel_state(T)`, `Cel.State.watch(ptr)`, `cel_mutate(ptr)`, `cel_remember`. |
| **[04-lifecycles.md](guides/04-lifecycles.md)** | Bind native OS, GPU, and socket resources to topological mount lifetimes. | `onAttach`, `onEnter`, `onExit(childCount)`, `onDetach` (LIFO), `CelLifecycle`. |
| **[05-tasks-and-coroutines.md](guides/05-tasks-and-coroutines.md)** | Write non-blocking multi-step asynchronous workflows with stackful fibers. | `CelTask`, `cel_task`, `cel_run`, `cel_cancel`, `cel_wait(ms)`, `cel_yield()`, `cel_await`. |
| **[06-transitions-and-motion.md](guides/06-transitions-and-motion.md)** | Ease visual scalars toward authoritative state with 0% idle overhead. | `cel_transition`, mid-flight retargeting, deterministic `dtMs`, 12 pure-C99 curves. |
| **[07-c99-ergonomics-arenas-and-data.md](guides/07-c99-ergonomics-arenas-and-data.md)** | Use CELS's everyday C99 ergonomics, bump arenas, reflection, and state migration. | `CelArena` / `CelRetain` / `CelSlabArena`, `CelString.format`, `CelData` / `CelInit`, `CelSlotPool`, `CelError`, `<cels/cels.hpp>`, `visitStates` / `hydrateState`. |
| **[08-events-signals-broadcasts.md](guides/08-events-signals-broadcasts.md)** | Coordinate intra-session signals, cross-thread broadcasts, and task awaits. | 2-tier `cel_signal` / `cel_connect` & `cel_broadcast` / `cel_subscribe`, `CelEngine`, `cel_await`. |

---

## 2. Systems Architecture (`docs/architecture/`)

Low-level specifications covering memory layout, cache-line alignment, asymptotic complexity, and concurrency invariants.

| Architecture Deep-Dive | Description | Engineering Highlights |
| :--- | :--- | :--- |
| **[slot-table-architecture.md](architecture/slot-table-architecture.md)** | ~2 KiB `CelSession` control block, `CelMem` partitioning, and gap-buffer tables. | 64-byte cache-line alignment, 32-byte `CelSlotGroup`, nonmoving `dataArena`, freestanding static slabs. |
| **[recomposition-reconciler.md](architecture/recomposition-reconciler.md)** | Upward invalidation, $O(1)$ subtree skipping, and zero-`malloc` sibling moves. | Parameter `memcmp` memoization, `reorderScratch` block relocation, LIFO pruning, bounded convergence. |
| **[double-buffering-model.md](architecture/double-buffering-model.md)** | Lock-free front-buffer reads, staged mutations, and state schema evolution. | 32-byte `CelStateHeader`, `memcmp` dirty publish, `visitStates` / `hydrateState`, `CelSchema` migration, `CelTransactionBatch`. |
| **[fiber-coroutine-mechanics.md](architecture/fiber-coroutine-mechanics.md)** | Stackful cooperative coroutines behind an opaque C99 platform firewall. | Private `src/platform/fiber_platform.c`, `CELS_ENABLE_TASKS`, deterministic `elapsedClockMs` deadlines, unmount cancellation. |

---

## 3. Reference & Standards (`docs/reference/`)

Complete symbol tables, ISO C99 coding standards, and mathematical specifications.

| Reference Document | Description | Highlights |
| :--- | :--- | :--- |
| **[api-cheat-sheet.md](reference/api-cheat-sheet.md)** | Single-page lookup of all CELS 1.0 symbols organized by the 4-Zone Grammar. | Zone 1 (`CelPascalCase`), Zone 2 (`Cel.*` services), Zone 3 (`cel_snake_case`), Zone 4 (`onAttach`..`onDetach`), `<cels/cels.hpp>`. |
| **[coding-standards-c99.md](reference/coding-standards-c99.md)** | Authoritative ISO C99 portability, memory, `< 500`-LOC, and reactivity rules. | Strict `-std=c99 -Wpedantic -Werror`, struct padding discipline, `CelArena` lifetime rules, dual-config verification. |
| **[motion-spec.md](reference/motion-spec.md)** | Mathematical specification for easing curves, retargeting, and harmonic springs. | Exact formulas for all 12 pure-C99 curves, $C^0$ vs $C^1$ continuity, analytical spring ODE regimes, zero-idle epsilon bounds. |

---

## Suggested Reading Paths

### Building a C99 Application, Tool, or Terminal UI
1. Start with **[01-getting-started.md](guides/01-getting-started.md)** and **[07-c99-ergonomics-arenas-and-data.md](guides/07-c99-ergonomics-arenas-and-data.md)**.
2. Read **[02-compositions-and-tree.md](guides/02-compositions-and-tree.md)** and **[03-reactive-state.md](guides/03-reactive-state.md)** to structure your UI and state.
3. Keep **[api-cheat-sheet.md](reference/api-cheat-sheet.md)** open as a quick lookup.

### Studying Runtime Internals & Embedded / Engine Integration
1. Read **[slot-table-architecture.md](architecture/slot-table-architecture.md)** and **[recomposition-reconciler.md](architecture/recomposition-reconciler.md)**.
2. Read **[double-buffering-model.md](architecture/double-buffering-model.md)** for state migration hooks and `CelTransactionBatch` backend staging.
3. Review **[coding-standards-c99.md](reference/coding-standards-c99.md)** and the root **[README.md](../README.md)** for build flags and freestanding configuration.
