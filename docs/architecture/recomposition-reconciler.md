# CELS Architecture: Recomposition Reconciler & $O(1)$ Subtree Skipping

## 1. Architectural Motivation

Re-evaluating an entire UI or scene hierarchy of $N$ nodes on every frame costs $O(N)$ CPU work, evicting caches even when 99% of the tree is unchanged. CELS 1.0 eliminates redundant evaluation with a **deterministic, multi-pass gap-buffer reconciler** (`Cel.Session.step(&session, dtMs)`) that guarantees:

1. **$O(1)$ Clean-Subtree Bypass**: Any `CelComposable` whose memoized arguments match and whose subtree contains zero invalidated groups is skipped in a single cursor jump (`logicalCursor += 1 + groupSize`).
2. **Narrow Upward Dirty Marking**: Mutating a `cel_state` cell marks only subscribed leaf groups `CEL_GROUP_FLAG_INVALIDATED` and marks their ancestor spine `CEL_GROUP_FLAG_CONTAINS_INVALIDATED`, guiding the downward walk exclusively along dirty paths.
3. **Zero-`malloc` In-Place Sibling Relocation**: Keyed siblings (`cel_key`) that change order relocate in-place inside `session->groups` using pre-carved `session->reorderScratch`—preserving all child state and slot addresses even when moving $> 64$ groups.
4. **Same-Step Intra-Session Convergence**: `cel_signal` emissions during pass $k$ trigger bounded follow-up passes ($k + 1 \le \text{maxDrainIterations}$) within the same `step` call so child-to-parent signals settle with **0-frame latency**.

```
                  +-------------------------------------------+
                  |      Cel.Session.step(&session, dtMs)     |
                  |  1. Validate dtMs >= 0 & advance clockMs  |
                  |  2. Pull new engine broadcasts (own TLS)  |
                  |  3. Publish dirty backBuffers (memcmp)    |
                  +---------------------+---------------------+
                                        |
                                        v
                  +-------------------------------------------+
                  |          DrainInvalidationQueue           |
                  |  - Targets   |= INVALIDATED               |
                  |  - Ancestors |= CONTAINS_INVALIDATED      |
                  +---------------------+---------------------+
                                        |
                       +----------------+----------------+
                       |                                 |
                       v                                 v
          [ Clean & Args Unchanged ]        [ Dirty or Args Changed ]
          logicalCursor += 1 + groupSize    Execute body & child calls
          Return false (O(1) Skip!)         CelSessionExitGroup:
                                              - Prune unvisited branches (LIFO)
                                              - Reconcile omitted cel_has ops
                                              - Fire onExit(childCount)
```

---

## 2. Upward Invalidation Propagation

Tree evaluation runs **top-down** (pre-order), whereas reactive state mutations happen at arbitrary **leaf** subscribers. Before starting a pass, `DrainInvalidationQueue` converts queued subscriber group keys into group bitmask flags:

```c
typedef enum CelGroupFlags {
    CEL_GROUP_FLAG_NONE                 = 0u,
    CEL_GROUP_FLAG_INVALIDATED          = 1u << 0, /* Group body must re-execute      */
    CEL_GROUP_FLAG_CONTAINS_INVALIDATED = 1u << 1, /* Descendant dirty; must descend  */
    CEL_GROUP_FLAG_FRESH_MOUNT          = 1u << 2, /* Mounting for the first time     */
    CEL_GROUP_FLAG_PROVIDER             = 1u << 3  /* Holds slot-pinned CelContext    */
} CelGroupFlags;
```

For each invalidated group at logical index `i`:
1. Group `i` is marked `CEL_GROUP_FLAG_INVALIDATED`.
2. Its `parentIndex` chain is walked upward toward the root (`UINT32_MAX`), setting `CEL_GROUP_FLAG_CONTAINS_INVALIDATED` on each ancestor.
3. **Early Termination**: As soon as the upward walk encounters an ancestor that *already* has `CEL_GROUP_FLAG_CONTAINS_INVALIDATED` set, the climb stops immediately because the remainder of the spine to the root is already marked.

```
               [ Root: Group 0 ]                  CONTAINS_INVALIDATED
                      |
              [ SplitPane: Group 1 ]              CONTAINS_INVALIDATED
               /                 \
    [ Sidebar: Group 2 ]    [ Inspector: Group 9 ] CONTAINS_INVALIDATED
    (flags == 0 -> O(1) skip!)      |
                            [ ValueRow: Group 10 ] INVALIDATED (Target leaf!)
```

Notice that `SplitPane` descends only to reach `Inspector` $\rightarrow$ `ValueRow`, while `Sidebar` (and all of its descendants) is skipped in $O(1)$.

---

## 3. Quiet-Frame Fast Path

When an interactive application is idle—no watched `cel_state` cells changed, no signals or broadcasts arrived, no `CelTask` timers or `cel_transition` curves are active, and `isFullInvalidationPending` is `false`—`Cel.Session.needsStep(&session)` returns `false`, and `Cel.Session.step(&session, dtMs)` advances `elapsedClockMs` and exits immediately without traversing a single group or invoking a single function pointer.

Unconditionally on **every** exit path from `Cel.Session.step`, thread-local `s_tlsCurrentSession` is restored to its prior value (`prevSession`, typically `NULL`) so ambient session pointers never leak out of `step`.

---

## 4. Parameter Memoization & $O(1)$ Subtree Skipping

Every `CelComposable(Name, ...)` (supporting `0` to `4` typed parameters) packs its arguments into a compiler-generated `_CelArgs_##Name` struct after zeroing the struct with `memset(&_args, 0, sizeof(_args))` (eliminating uninitialized compiler padding holes).

When `CelSessionEnterGroup(s, key, &_args, sizeof(_args), &_slot)` runs at `logicalCursor`:

1. **Key Match & Parameter Equality Check**:
   If the cached group at `logicalCursor` matches `key`, CELS compares `&_args` against the group's pinned argument bytes in `dataArena` via `memcmp`.
   - If `memcmp != 0`: the cached argument slot is updated with `&_args` and the group is marked `CEL_GROUP_FLAG_INVALIDATED`.
   - If `memcmp == 0` **and** `(cached->flags & (CEL_GROUP_FLAG_INVALIDATED | CEL_GROUP_FLAG_CONTAINS_INVALIDATED)) == 0`:
     ```c
     s->activeStack[depth]     = 0u;
     s->groupIndexStack[depth] = cursor;
     s->logicalCursor         += 1u + (uint32_t)cached->groupSize;
     return false; /* Body skipped in O(1)! */
     ```
2. **Constant-Time Proof**:
   Whether the skipped subtree contains $5$ or $5{,}000$ transitive child groups, advancing `logicalCursor` executes zero reads on descendant memory.

---

## 5. `cel_key` Branch Identity & Zero-`malloc` Sibling Reordering

### 5.1 Disambiguating Conditional Branches (`cel_key`)

In C99, mutually exclusive `if / else` or `switch` branches execute at the same parent cursor position. Wrapping structural branches in `cel_key(CEL_ID("..."))` gives each branch a distinct group key so switching branches prunes the old branch (running its `onDetach` destructors) and mounts the new branch cleanly:

```c
if (view->mode == VIEW_MODE_GRAPH) {
    cel_key(CEL_ID("View_Graph")) { NodeGraphCanvas(view); }
} else {
    cel_key(CEL_ID("View_Table")) { PropertyTable(view); }
}
```

### 5.2 In-Place Relocation via `session->reorderScratch`

When dynamic list items keyed with `cel_key(CelKeyIndex(CEL_ID("Row"), item->id))` permute order, `CelSessionEnterGroup` scans forward across sibling roots (`i += 1 + candidate->groupSize`) inside the current parent's span.

If a matching sibling subtree is found ahead at `matchIdx > cursor` with size `movedCount = 1 + groupSize`:
1. `MoveGroupGap(s, totalGroups)` consolidates active groups contiguously.
2. `memcpy(s->reorderScratch, &s->groups[matchIdx], movedCount * sizeof(CelSlotGroup))` copies the moving subtree into the session's pre-carved `reorderScratch` table (`capacity == maxGroups`—**zero `malloc` even when `movedCount > 64`**!).
3. `memmove` shifts `[cursor, matchIdx)` right by `movedCount`, and `memcpy` places the moved subtree at `cursor`.
4. `parentIndex` links across `[cursor, matchIdx + movedCount)` are updated in a single linear pass.

All `cel_remember` and `cel_state` pointers inside the relocated subtree remain 100% intact without remounting.

---

## 6. Group Exit, `cel_has` Diffing & LIFO Subtree Pruning

When an active group finishes executing its body, `CelSessionExitGroup(s)` runs three deterministic finalization steps:

1. **Prune Unvisited Trailing Children (`CelPruneSubtree`)**:
   Any child groups from the prior pass residing between `s->logicalCursor` and `expectedEnd` were omitted during this evaluation pass and are pruned immediately:
   - Lifecycle `onDetach` hooks and `cel_remember` destructors fire in **strict reverse (LIFO) order**—children always tear down before their parents, and active `CelTask` fibers run `cel_cancel { ... }` before fiber stack release.
   - Pruned group keys are unsubscribed from all `CelStateCell.watcherKeys` arrays.
   - Slot allocations are released and ancestor `groupSize` counts are decremented.
2. **Reconcile Declarative `cel_has` Components**:
   Any component declared via `cel_has(Type, ...)` on the previous pass of this group that was *not* re-declared during the current pass automatically stages a `CEL_OP_REMOVE` operation into the active `CelTransactionBatch`.
3. **Invoke `onExit(childCount)`**:
   If the group armed an `onExit(n)` clause, it executes with the exact count of direct child groups mounted beneath this group.

---

## 7. Multi-Pass Convergence Guarantee

When a child emits `cel_signal(Type, ...)` and an ancestor `cel_connect(Type, sig)` handler mutates state via `cel_mutate(ptr)`, CELS publishes the dirty back buffer and repeats the invalidation drain within the **same** `Cel.Session.step` call:

- For acyclic signal-to-state dataflow (standard UDF), convergence completes in 2 passes within a single frame step.
- If user code accidentally creates an unguarded signal/mutation cycle, the loop halts deterministically at `maxDrainIterations` (default `8`), records `CEL_ERR_DID_NOT_CONVERGE` via `CelError.report`, restores `s_tlsCurrentSession`, and returns `CEL_ERR_DID_NOT_CONVERGE` without hanging the thread.
