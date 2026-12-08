# CELS 1.0 API Reference & 4-Zone Cheat Sheet

> **Header**: `#include <cels/cels.h>` *(Optional C++20 bridge overlay: `#include <cels/cels.hpp>`)*  
> **CMake Target**: `Cel::Cels`  
> Single-page lookup of all CELS 1.0 declarations, services, directives, and lifecycle clauses organized by the **4-Zone Lexical Scoping Grammar**.

---

## Allowed Calling Scopes Legend

| Scope Token | Execution Context |
| :--- | :--- |
| **`FILE`** | File or header scope outside any function body. |
| **`COMPOSITION`** | Inside a root `CelComposition` body during `Cel.Session.step`. |
| **`COMPOSABLE`** | Inside a `CelComposable` body during `Cel.Session.step`. |
| **`LIFECYCLE`** | Inside `CelLifecycle`, `CelComposable`, or `CelComposition` lifecycle scope. |
| **`HANDLER`** | Inside `cel_connect`, `cel_subscribe`, `onAttach`, or host callbacks outside render evaluation. |
| **`TASK_RUN`** | Inside `cel_run { ... }` of a `CelTask` (or helper subroutines called by `cel_run`). |
| **`TASK_CANCEL`** | Inside `cel_cancel { ... }` of a `CelTask`. |
| **`HOST`** | Imperative `main()`, CLI command, engine loop, or test harness. |
| **`ANY`** | Pure value constructor or thread-safe operation usable in any expression. |

---

## Zone 1: `CelPascalCase` Types, Declarations, Arenas & Value Constructors

### 1.1 File-Scope Declarations

| Macro | Signature | Scope | Description |
| :--- | :--- | :---: | :--- |
| `CelData` | `CelData(Name[, (Type, field, default), ...])` | `FILE` | Emits `typedef struct Name`, defaults, and `CelStructSchema` (`0..64` fields). |
| `CelContext` | `CelContext(Name[, (Type, field, default), ...])` | `FILE` | Declares a `CelData`-backed ambient context type for `CelProvider`. |
| `CelComposition` | `CelComposition(Name)`<br>`CelComposition(Name, PtrType, param)` | `FILE` | Declares a root composition (`void Name(void *userData)` ABI). |
| `CelComposable` | `CelComposable(Name[, Type, arg, ...])` | `FILE` | Declares a memoized composable (`0..4` typed args; $O(1)$ skip when clean). |
| `CelLifecycle` | `CelLifecycle(Name[, Type, param])` | `FILE` | Declares a reusable resource lifecycle controller (`onAttach`..`onDetach`). |
| `CelTask` | `CelTask(Name[, Type, arg, ...])` | `FILE` | Declares a stackful cooperative coroutine (`0..4` typed args; `CELS_ENABLE_TASKS`). |
| `CEL_DEFINE_HANDLE` | `CEL_DEFINE_HANDLE(HandleName)` | `FILE` | Defines a 64-bit `{ uint32_t id; uint32_t generation; }` generational handle + helpers. |
| `CEL_STRUCT_SCHEMA` | `CEL_STRUCT_SCHEMA(Type, CEL_FIELD_DESC(...), ...)` | `FILE` | Attaches reflection metadata to an existing plain C struct. |
| `CEL_ENUM_SCHEMA` | `CEL_ENUM_SCHEMA(EnumType, { "NAME", VAL }, ...)` | `FILE` | Attaches reflection metadata to an existing C `enum`. |

### 1.2 Scoped Arenas, Value Constructors & Pool Helpers

| Symbol | Signature | Scope | Return / Effect |
| :--- | :--- | :---: | :--- |
| `CelInit` | `CelInit(Type[, .field = val, ...])` | `ANY` | Value of `Type` with `CelData` defaults and zero-preserving overrides. |
| `CelProvider` | `CelProvider(ContextType[, .field = val, ...]) { ... }` | `COMPOSITION`, `COMPOSABLE` | Pins value-copied `ContextType` in slot memory for descendant `cel_context`. |
| `CelArena` | `CelArena { ... }` | `HOST`, `HANDLER` | Opens a TLS bump arena that rewinds automatically on `}` or early `return`. |
| `CelRetain` | `CelRetain { ... }` | Inside `CelArena` | Promotes allocations inside the block to the caller's enclosing arena. |
| `CelSlabArena` | `CelSlabArena(sizeBytes) { ... }` | `HOST`, `HANDLER` | Carves a 64B-aligned fixed stack buffer as the active bump arena (0 syscalls). |
| `CelAlloc` | `CelAlloc(Type)` | Active Arena | Zeroed, 16B-aligned `Type *` from the active arena. |
| `CelAllocArray` | `CelAllocArray(Type, count)` | Active Arena | Overflow-checked zeroed `Type *` array from the active arena. |
| `CelStr` | `CelStr("lit")` / `CelStr(ptr, len)` | `ANY` | 16-byte immutable UTF-8 string slice (`{ data, len }`). |
| `CelStrCstr` | `CelStrCstr(cstr)` | `ANY` | `CelStr` measured from a NUL-terminated `const char *` (`NULL`-safe). |
| `CEL_STR_FMT` | `CEL_STR_FMT(slice)` | `ANY` | Expands `(int)slice.len, slice.data` for `%.*s` `printf` formatting. |
| `CelBytes` | `CelBytes(ptr, len)` | `ANY` | 16-byte immutable byte slice (`{ const uint8_t *data; size_t len; }`). |
| `CEL_ID` | `CEL_ID("literal")` | `ANY` | 64-bit FNV-1a hash (`CelId`) of a string literal. |
| `CelKeyIndex` | `CelKeyIndex(baseKey, index)` | `ANY` | Combines a base `CelId` with a 64-bit list item ID/index. |
| `CelPoolInit` | `CelPoolInit(&pool, memOrNull, ElemType, cap)` | `HOST`, `HANDLER` | Initializes `CelSlotPool` (`NULL` allocates from active `CelArena`). |
| `CelPoolAdd` | `CelPoolAdd(&pool, HandleType, ElemType, &val)` | `HOST`, `HANDLER` | Inserts `val` and returns a typed `HandleType`. |
| `CelPoolGet` | `CelPoolGet(&pool, HandleType, ElemType, h)` | `ANY` | Resolves `h` to `ElemType *` in $O(1)$ (`NULL` if stale or freed). |
| `CelPoolFree` | `CelPoolFree(&pool, HandleType, h)` | `HOST`, `HANDLER` | Zeroes slot, bumps generation, and pushes index onto free list. |

---

## Zone 2: `Cel.*` Runtime Services & Companion APIs

### 2.1 Reactive State, Session & Engine (`Cel.State`, `Cel.Session`, `Cel.Engine`)

| Service Call | Signature | Scope | Description |
| :--- | :--- | :---: | :--- |
| `Cel.State.watch` | `const void *Cel.State.watch(const void *statePtr)` | `COMPOSABLE`, `COMPOSITION` | Validates `statePtr` in session registry and subscribes active group (`NULL` on error). |
| `Cel.Session.create` | `CelResult Cel.Session.create(&s[, .profile = ..., .slab = ...])` | `HOST` | Initializes ~2 KiB `CelSession` (`MICRO_16K`, `TUI_256K`, `APP_1M`, `GAME_8M`). |
| `Cel.Session.drop` | `void Cel.Session.drop(&s)` | `HOST` | Prunes mounted trees (running LIFO `onDetach`) and releases `CelMem`. |
| `Cel.Session.attachRoot` | `CelResult Cel.Session.attachRoot(&s, id, rootFn, userData)` | `HOST` | Mounts or rebinds a root `CelComposition` in place. |
| `Cel.Session.detachRoot` | `void Cel.Session.detachRoot(&s, id)` | `HOST` | Unmounts a root composition and runs LIFO destructors. |
| `Cel.Session.step` | `CelResult Cel.Session.step(&s, float dtMs)` | `HOST` | Advances virtual clock by `dtMs`, drains broadcasts/signals, and reconciles dirty groups. |
| `Cel.Session.needsStep` | `bool Cel.Session.needsStep(&s)` | `HOST` | Returns `true` if dirty state, messages, tasks, or transitions await evaluation. |
| `Cel.Session.invalidateAll` | `void Cel.Session.invalidateAll(&s)` | `HOST` | Marks all mounted groups dirty without resetting `FRESH_MOUNT` or state cells. |
| `Cel.Session.visitStates` | `void Cel.Session.visitStates(&s, visitorFn, userData)` | `HOST` | Iterates live state cells via read-only `CelStateView`. |
| `Cel.Session.hydrateState` | `CelResult Cel.Session.hydrateState(&s, pathKey, typeId, bytes)` | `HOST`, `HANDLER` | Validates and stages external snapshot bytes into `backBuffer`. |
| `Cel.Session.setMigrateHook` | `void Cel.Session.setMigrateHook(&s, hookFn, userData)` | `HOST` | Installs custom post-`CelSchema` state migration hook. |
| `Cel.Session.commitTransactions` | `uint32_t Cel.Session.commitTransactions(&s, handler, ctx)` | `HOST` | Drains active `CelTransactionBatch` synchronously through `handler`. |
| `Cel.Session.swapTransactionBatches` | `void Cel.Session.swapTransactionBatches(&s)` | `HOST` | Flips active and ready `CelTransactionBatch` buffers for lockless worker handoff. |
| `Cel.Session.readyBatch` | `const CelTransactionBatch *Cel.Session.readyBatch(&s)` | `ANY` | Returns the swapped ready batch for worker-thread consumption. |
| `Cel.Session.clearReadyBatch` | `void Cel.Session.clearReadyBatch(&s)` | `ANY` | Resets the ready batch after worker consumption. |
| `Cel.Engine.create` | `CelResult Cel.Engine.create(&e[, .profile = ..., .mode = ...])` | `HOST` | Initializes multi-session `CelEngine` and thread-safe broadcast ring. |
| `Cel.Engine.drop` | `void Cel.Engine.drop(&e)` | `HOST` | Stops worker sessions, drops all sessions, and releases engine resources. |
| `Cel.Engine.mainSession` | `CelSession *Cel.Engine.mainSession(&e)` | `HOST` | Returns pointer to the primary main-thread `CelSession`. |
| `Cel.Engine.spawnSession` | `CelResult Cel.Engine.spawnSession(&e, name, prof, fn, ud, ms)` | `HOST` | Spawns a named supervised worker `CelSession` (`CELS_ENABLE_THREADS`). |
| `Cel.Engine.broadcast` | `CelResult Cel.Engine.broadcast(&e, typeId, payload, size)` | `ANY` | Thread-safe imperative broadcast push onto `e`'s ring. |
| `Cel.Engine.step` | `CelResult Cel.Engine.step(&e, float dtMs)` | `HOST` | Steps supervised sessions deterministically by `dtMs`. |
| `Cel.Engine.requestQuit` | `void Cel.Engine.requestQuit(&e)` | `ANY` | Signals the engine loop to exit cleanly (`Cel.Engine.shouldQuit(&e)`). |

### 2.2 Ergonomics Services (`CelError`, `CelMemory`, `CelString`, `CelSchema`, `Cel.SlotPool`)

| Service | Operations |
| :--- | :--- |
| **`CelError`** | `report(code, domain, origin, msg)` · `last()` · `message()` · `code()` · `name(code)` · `print()` · `clear()` |
| **`CelMemory`** | `create()` · `createWithMax(bytes)` · `fromSlab(buf, bytes)` · `clear(&mem)` · `drop(&mem)` · `alloc(memOrNull, sz)` · `allocZeroed(memOrNull, sz)` · `allocAligned(memOrNull, sz, align)` · `stats(memOrNull)` |
| **`CelString`** | `format(fmt, ...)` *(256 KiB TLS ring)* · `retain(str)` *(into active `CelArena`/`CelRetain`)* · `retainTo(&mem, str)` · `toCstr(str)` · `equals(a, b)` · `startsWith(s, pre)` · `endsWith(s, suf)` · `subslice(s, off, len)` · `hash64(s)` |
| **`CelSchema`** | `typeId(schema)` · `layoutHash(schema)` · `findField(schema, name)` · `validate(schema)` · `validateValue(schema, ptr, sz)` · `diffFields(...)` · `applyPatch(...)` · `migrateFields(oldS, oldP, newS, newP)` |
| **`Cel.SlotPool`** | `init(&pool, memOrNull, sz, align, cap)` · `clear(&pool)` · `allocSlot(&pool, initPtr)` · `freeSlot(&pool, rawH)` · `isAlive(&pool, rawH)` · `resolve(&pool, rawH)` · `resolveConst(&pool, rawH)` |

---

## Zone 3: `cel_snake_case` Directives

| Directive | Signature | Scope | Description |
| :--- | :--- | :---: | :--- |
| `cel_auto` | `cel_auto CelSession s = {0};` *(or `CelEngine`, `CelMem`)* | Function local | Attaches `CEL_CLEANUP` automatic drop on scope exit or early `return`. |
| `cel_schema` | `const CelStructSchema *s = cel_schema(Type);` | `ANY` | Resolves the compile-time `CelStructSchema` emitted by `CelData(Type, ...)`. |
| `cel_source_here` | `cel_source_here()` | `ANY` | Captures `{ __FILE__, __LINE__, 0 }` as `CelSourceOrigin` for `CelError.report`. |
| `cel_state` | `Type *p = cel_state(Type[, .field = val, ...]);` | `COMPOSITION`, `COMPOSABLE` | Allocates/resolves hoisted double-buffered state seeded from `CelData` defaults. |
| `cel_remember` | `Type *p = cel_remember(Type, init[, onDestroy]);` | `COMPOSITION`, `COMPOSABLE` | Allocates/resolves private address-stable slot memory with optional unmount hook. |
| `cel_mutate` | `cel_mutate(statePtr) { this->field = val; }` | `HANDLER`, `TASK_RUN`, `TASK_CANCEL` | Stages modifications into `backBuffer` (C99 only; use `cels::mutate` in C++20). |
| `cel_key` | `cel_key(keyExpr) { ... }` | `COMPOSITION`, `COMPOSABLE` | Assigns distinct structural identity to conditional branches and dynamic list items. |
| `cel_context` | `const Type *ctx = cel_context(Type);` | `COMPOSITION`, `COMPOSABLE` | Looks up the nearest enclosing `CelProvider(Type, ...)` value (`NULL` if absent). |
| `cel_lifecycle` | `cel_lifecycle(LifecycleName[, arg]);` | `COMPOSITION`, `COMPOSABLE` | Binds a `CelLifecycle` controller to the current group. |
| `cel_signal` | `cel_signal(Type[, .field = val, ...]);` | `COMPOSITION`, `COMPOSABLE`, `TASK_RUN` | Emits an intra-session Tier-1 signal (0 locks, same-step convergence). |
| `cel_connect` | `cel_connect(Type[, var]) { ... }` | `COMPOSITION`, `COMPOSABLE` | Handles unconsumed intra-session Tier-1 signals of `Type`. |
| `cel_broadcast` | `cel_broadcast([(&engine), ]Type[, .f = v, ...]);` | `ANY` | Publishes a thread-safe Tier-2 broadcast (ambient or explicit `(&engine)`). |
| `cel_subscribe` | `cel_subscribe(Type[, var]) { ... }` | `COMPOSITION`, `COMPOSABLE` | Subscribes to Tier-2 broadcasts drained onto the current session. |
| `cel_transition` | `cel_transition(target[, .durationMs = ..., .curve = ...])` | `COMPOSABLE` | Eases scalar toward `target` using deterministic session `dtMs` and 0% settled idle. |
| `cel_task` | `CelTaskStatus st = cel_task(TaskName[, ...]);` | `COMPOSITION`, `COMPOSABLE` | Mounts/steps a `CelTask` coroutine and returns `{ isRunning, isDone, isCancelled }`. |
| `cel_run` | `cel_run { ... }` | Inside `CelTask` | Defines the cooperative coroutine body of a `CelTask`. |
| `cel_cancel` | `cel_cancel { ... }` | Inside `CelTask` | Optional cleanup block run on structural unmount or `cel_task_cancel()`. |
| `cel_wait` | `cel_wait(delayMs);` | `TASK_RUN` | Suspends task fiber for `delayMs` virtual milliseconds on the session clock. |
| `cel_yield` | `cel_yield();` | `TASK_RUN` | Suspends task fiber until the next session `step`. |
| `cel_await` | `bool ok = cel_await(Type, &out[, timeoutMs]);` | `TASK_RUN` | Suspends task fiber until `Type` arrives (`true`) or `timeoutMs` expires (`false`). |
| `cel_task_cancel` | `cel_task_cancel();` | `TASK_RUN` | Aborts the active task fiber from any call depth and runs `cel_cancel`. |
| `cel_has` | `cel_has(Type[, .field = val, ...]);` | `COMPOSITION`, `COMPOSABLE` | Declaratively reconciles component `Type` (`CEL_OP_SET` / auto `CEL_OP_REMOVE`). |
| `cel_stage_set` | `cel_stage_set(targetId, Type[, .field = val, ...])` | `COMPOSITION`, `COMPOSABLE`, `TASK_RUN` | Appends `CEL_OP_SET` into the active `CelTransactionBatch`. |
| `cel_stage_remove` | `cel_stage_remove(targetId, Type)` | `COMPOSITION`, `COMPOSABLE`, `TASK_RUN` | Appends `CEL_OP_REMOVE` into the active `CelTransactionBatch`. |
| `cel_stage_delete` | `cel_stage_delete(targetId)` | `COMPOSITION`, `COMPOSABLE`, `LIFECYCLE` | Appends `CEL_OP_DELETE` into the active `CelTransactionBatch`. |
| `cel_stage_custom` | `cel_stage_custom(opCode, targetId, Type[, ...])` | `COMPOSITION`, `COMPOSABLE`, `TASK_RUN` | Appends a custom opcode (`>= CEL_OP_CUSTOM`) into the active `CelTransactionBatch`. |

---

## Zone 4: Scoped Lifecycle Clauses

Valid **exclusively** inside `CelComposable`, `CelComposition`, or `CelLifecycle` bodies (disable via `#define CEL_NO_SHORT_DSL` in low-level adapter files if desired):

| Clause | Phase | Behavior |
| :--- | :---: | :--- |
| `onAttach { ... }` | `CEL_LIFECYCLE_ATTACH` | Executes once on initial mount into the slot table. |
| `onEnter { ... }` | `CEL_LIFECYCLE_ENTER` | Executes on every active evaluation pass of the group. |
| `onExit(childCount) { ... }` | `CEL_LIFECYCLE_EXIT` | Executes when the group finishes evaluating children (`uint32_t childCount`). |
| `onDetach { ... }` | `CEL_LIFECYCLE_DETACH` | Executes once on prune or session drop in **strict LIFO order**. |

---

## Optional C++20 Bridge Overlay (`<cels/cels.hpp>`)

Zero-STL, `-fno-exceptions -fno-rtti` header-only helpers for private `src/*_bridge.cpp` SDK adapters:

| C++20 Symbol | Equivalent C99 Construct |
| :--- | :--- |
| `cels::Arena` / `cels::Retain` / `cels::SlabArena<Bytes>` | `CelArena` / `CelRetain` / `CelSlabArena(Bytes)` |
| `cels::AutoMem` / `cels::AutoSession` / `cels::AutoEngine` | `cel_auto CelMem` / `cel_auto CelSession` / `cel_auto CelEngine` |
| `CelCppInit(Type[, [](Type &v){ ... }])` | `CelInit(Type[, .field = val, ...])` |
| `cels::watch(statePtr)` | `Cel.State.watch(statePtr)` |
| `cels::mutate(statePtr, [&](Type &next){ ... })` | `cel_mutate(statePtr) { this->... }` |
