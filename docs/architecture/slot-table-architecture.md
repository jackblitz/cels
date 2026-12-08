# CELS Architecture: ~2 KiB `CelSession`, Contiguous Slot Table & Gap Buffer

## 1. Executive Summary & Design Philosophy

The central engineering goal of CELS 1.0 (**C**omposition, **E**valuation, **L**ifecycle, and **S**tate) is to provide declarative, reactive hierarchical composition in strict ISO C99 with **zero runtime heap allocations during recomposition**, **provable asymptotic bounds**, and **64-byte cache-line-aligned data-oriented layouts**.

Conventional retained-mode UI and scene-graph toolkits represent trees as pointer-chased heap objects, incurring allocator lock contention, L1/L2 cache misses, fragmentation, and complex teardown bugs. CELS replaces pointer graphs with two clean primitives:

1. **A Stack-Safe ~2 KiB `CelSession` Control Struct**: Enforced at compile time (`CEL_STATIC_ASSERT(sizeof(CelSession) <= 4096, ...)`), allowing `cel_auto CelSession session = {0};` to live safely on any thread stack or inside an embedding struct without multi-megabyte stack frames.
2. **A Contiguous 64-Byte-Aligned `CelMem` Partition**: All variable-capacity session tables (`groups`, `reorderScratch`, `slots`, `stateCells`, `cleanups`, `invalidationQueue`, `eventQueue`, `transactionBatches[2]`, and the nonmoving `dataArena`) are carved once at `Cel.Session.create` time from either a virtual `CelMem` arena (committing 64 KiB OS pages on demand) or a caller-supplied 64B-aligned static byte buffer on freestanding targets.

```
+===================================================================================================+
|                     64-BYTE ALIGNED CelMem BACKING ARENA (Virtual or Static Slab)                 |
+========================+========================+====================+============================+
|   GROUPS GAP BUFFER    |   REORDER SCRATCH      |  SLOT ALLOC TABLE  |   STATE / EVENT / TX       |
|  CelSlotGroup[maxGrp]  |  CelSlotGroup[maxGrp]  | CelSlotAllocation  |   + NONMOVING dataArena    |
|  (32 B each, 2 / CL)   |  (Zero-malloc moves)   |  (16 B each, 4/CL) |  (Pinned 8B/16B payloads)  |
+========================+========================+====================+============================+
```

---

## 2. Workload Capacity Profiles & Partition Sizing

Modern x86-64 and ARM64 CPUs fetch memory in 64-byte cache lines. CELS aligns `CelSession`, `CelMem`, and every internal table partition to 64-byte boundaries (`CEL_ALIGN64`) in descending alignment order (`64B` $\rightarrow$ `32B` $\rightarrow$ `16B` $\rightarrow$ `8B`) so no metadata record straddles a cache-line boundary.

### 2.1 Canonical `CelSessionProfile` Budgets

Developers select a workload profile when calling `Cel.Session.create(&session, .profile = ...)` (or `Cel.Engine.create(&engine, .profile = ...)`):

| Profile | Budget | `maxGroups` / `maxSlots` | `maxStates` | `maxCleanups` | `txOps` / `txBytes` ($\times 2$) | `dataArenaSize` | Target Domain |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | :--- |
| `CEL_PROFILE_MICRO_16K` | 16 KiB | 32 | 8 | 32 | 16 / 512 B | ~6.2 KiB | Bare-metal MCUs, micro-widgets, stack slabs |
| `CEL_PROFILE_TUI_256K` | 256 KiB | 512 | 128 | 512 | 256 / 8 KiB | ~123 KiB | Terminal UIs, CLI dashboards, worker sessions |
| `CEL_PROFILE_APP_1M` *(Default)* | 1 MiB | 2,048 | 512 | 2,048 | 1,024 / 32 KiB | ~492 KiB | Desktop tools & multi-panel applications |
| `CEL_PROFILE_GAME_8M` | 8 MiB | 8,192 | 2,048 | 8,192 | 4,096 / 128 KiB | ~5.9 MiB | Large game HUDs, scene trees & studio editors |

### 2.2 Virtual `CelMem` vs. Zero-Syscall Static Slab Mode

`CelSessionCreateArgs` supports two backing modes without changing a single line of composable code:

1. **Virtual `CelMem` Mode (Default, `.slab = NULL`)**:
   Reserves virtual address space up to the profile budget via `CelMemory.createWithMax(budgetBytes)` and commits physical 64 KiB pages lazily on demand—using zero `malloc` calls.
2. **Freestanding Static Slab Mode (`.slab = buf, .slabBytes = sizeof(buf)`)**:
   Wraps a caller-owned 64-byte-aligned buffer via `CelMemory.fromSlab(buf, bytes)` with **zero OS syscalls**:
   ```c
   static CEL_ALIGN64 uint8_t s_embeddedSlab[CEL_KB(16)];

   cel_auto CelSession session = {0};
   CelResult res = Cel.Session.create(&session,
       .profile   = CEL_PROFILE_MICRO_16K,
       .slab      = s_embeddedSlab,
       .slabBytes = sizeof(s_embeddedSlab)
   );
   ```
   If a caller supplies an unaligned buffer or `< 4 KiB`, `Cel.Session.create` records an actionable diagnostic via `CelError.report(CEL_ERR_INVALID_ARG, ...)` and returns `CEL_ERR_INVALID_ARG` (never silently falling back to heap allocation).

---

## 3. Structural Node Topology: 32-Byte `CelSlotGroup`

Every mounted `CelComposition`, `CelComposable`, `cel_key` scope, and `CelProvider` scope occupies exactly one 32-byte `CelSlotGroup` record in `session->groups`:

```c
typedef struct CelSlotGroup {
    uint64_t key;         /* Offset  0 (8 B): Stable callsite / cel_key FNV-1a hash */
    uint64_t userData;    /* Offset  8 (8 B): Monotonic groupId identity            */
    uint32_t parentIndex; /* Offset 16 (4 B): Logical index of enclosing parent     */
    uint32_t slotIndex;   /* Offset 20 (4 B): First byte offset in dataArena        */
    uint16_t slotCount;   /* Offset 24 (2 B): Cumulative arena byte footprint       */
    uint16_t groupSize;   /* Offset 26 (2 B): Transitive descendant group count     */
    uint16_t nodeCount;   /* Offset 28 (2 B): Materialized backend node tally       */
    uint16_t flags;       /* Offset 30 (2 B): Invalidation, mount & provider flags  */
} CelSlotGroup;

CEL_STATIC_ASSERT(sizeof(CelSlotGroup) == 32u, cel_slot_group_size_32);
```

```
Byte Offset:
 0                   8                  16        20        24   26   28   30   32
+-------------------+-------------------+---------+---------+----+----+----+----+
|        key        |     userData      |parentIdx|slotIndex|slot|grp |node|flag|
|      (uint64)     |     (uint64)      | (uint32)| (uint32)| cnt|size| cnt|bits|
+-------------------+-------------------+---------+---------+----+----+----+----+
|                  Group 2k                     |                 Group 2k + 1                  |
+===============================================+===============================================+
|                                64-BYTE L1 CPU CACHE LINE                                      |
+===============================================================================================+
```

Because `sizeof(CelSlotGroup) == 32`, **two groups pack into every 64-byte L1 cache line** with zero compiler padding holes. Traversing 100 groups touches at most 50 cache lines sequentially.

---

## 4. Groups Gap Buffer & Nonmoving `dataArena`

CELS separates **structural tree topology** (which shifts when conditional branches mount, prune, or reorder) from **payload storage** (which must remain address-stable for pointers held across frames):

### 4.1 Structural Groups Gap Buffer

`session->groups` stores the pre-order depth-first layout of the active tree partitioned by an unallocated `[groupsGapStart, groupsGapEnd)` gap:

```
Physical groups[] Array:
[ Group 0 ][ Group 1 ][ Group 2 ][   GAP   ][   GAP   ][ Group 3 ][ Group 4 ]
^                                ^                     ^
0                         groupsGapStart         groupsGapEnd
```

- **Logical-to-Physical Translation ($O(1)$)**:
  ```c
  CEL_INLINE uint32_t CelGroupLogicalToPhysical(const CelSession *s, uint32_t logical) {
      return (logical < s->groupsGapStart)
          ? logical
          : logical + (s->groupsGapEnd - s->groupsGapStart);
  }
  ```
- **Gap Movement ($O(k)$ where $k = |\text{groupsGapStart} - \text{targetLogical}|$)**:
  In steady-state frames where tree structure is unchanged, no gap movement occurs. During localized branch mounts or unmounts, `MoveGroupGap` shifts only the delta between the previous edit site and the current cursor via `memmove`.

### 4.2 Nonmoving `dataArena` & 16-Byte `CelSlotAllocation`

Pointers returned by `cel_remember(T, init)`, `cel_state(T)`, `cel_context(T)`, and `CelComposable` memoization slots must **never move in memory** while their owning group remains mounted. Each slot allocation is indexed by a 16-byte descriptor (4 descriptors per 64-byte cache line):

```c
typedef struct CelSlotAllocation {
    uint32_t groupId;     /* Owning group->userData identity */
    uint32_t slotOffset;  /* Ordinal offset within the group */
    uint32_t arenaOffset; /* Pinned byte offset in dataArena */
    uint16_t size;        /* Aligned byte reservation        */
    uint16_t userSize;    /* Exact sizeof(T)                 */
} CelSlotAllocation;

CEL_STATIC_ASSERT(sizeof(CelSlotAllocation) == 16u, cel_slot_alloc_size_16);
```

1. **Initial Mount**: Carves aligned bytes from `session->dataArena`, records `(groupId, slotOffset, arenaOffset, size, userSize)`, initializes from `initVal`, and returns `&session->dataArena[arenaOffset]`.
2. **Subsequent Recompositions**: Uses a per-session `slotSearchHint` cursor (thread-safe per `CelSession`, zero static globals) to resolve `(groupId, slotOffset)` in amortized $O(1)$ and returns the exact same `&session->dataArena[arenaOffset]` address.

---

## 5. Parent Chain Integrity & Renumbering

Each `CelSlotGroup` stores its enclosing `parentIndex` as a logical group index (`UINT32_MAX` for root compositions) so leaf invalidations can walk upward to the root in $O(\text{depth})$.

Whenever $m$ groups are inserted or pruned at logical threshold $T$, all active groups after $T$ shift logical indices by $\Delta = \pm m$. CELS scans the physical `groups` array once (skipping `[groupsGapStart, groupsGapEnd)`) and adjusts `group->parentIndex += delta` for every surviving group with `parentIndex >= T`—preserving parent-chain integrity across arbitrary structural edits.

---

## 6. Zero-`malloc` Runtime Guarantee

| Runtime Operation | Backing Storage | Heap Allocations (`malloc` / `free`) |
| :--- | :--- | :---: |
| `CelSession` variable on stack | ~2 KiB stack struct (`<= 4096` B) | **0** |
| Session table creation | Single `CelMem` virtual reserve or static slab | **0** |
| Mounting `CelComposition` / `CelComposable` | `session->groups` gap buffer | **0** |
| `cel_remember` / `cel_state` / `CelProvider` | `session->dataArena` + `session->stateCells` | **0** |
| Reordering sibling subtrees (any size $\le \text{maxGroups}$) | Pre-carved `session->reorderScratch` | **0** |
| Pruning unmounted branches (`onDetach`) | LIFO cleanup walk + gap expansion | **0** |
| `cel_signal`, `cel_broadcast`, `cel_stage_*` | Pre-carved circular event & transaction buffers | **0** |
