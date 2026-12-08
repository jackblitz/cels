# 02. Compositions & the Tree Hierarchy

In CELS 1.0, user interfaces, terminal dashboards, and scene hierarchies are written as trees of pure ISO C99 functions. Instead of allocating heap widget objects, CELS records mounted calls inside a cache-aligned **Slot Table** (`CelSlotGroup`), automatically skipping unchanged subtrees in $O(1)$ and tearing down omitted branches in LIFO order.

---

## 1. `CelComposition` vs. `CelComposable`

CELS separates tree functions into two roles:

| Role | Zone-1 Macro | Purpose | Typical Scope |
| :--- | :--- | :--- | :--- |
| **Composition** | `CelComposition` | Top-level root attached to a `CelSession` via `Cel.Session.attachRoot`. | 1 per window, screen, tool workspace, or worker session. |
| **Composable** | `CelComposable` | Reusable child node accepting `0..4` memoized parameters under an active parent. | Panels, toolbars, rows, cards, gauges, badges. |

```
CelSession (~2 KiB control block)
 └── CelComposition: WorkspaceRoot
      ├── CelProvider(ThemeContext, ...)
      │    ├── CelComposable: HeaderToolbar(title)
      │    └── CelComposable: InspectorPane(selectionState)
      │         ├── cel_key("Tab_Props") -> PropertyRows(selectionState)
      │         └── cel_key("Tab_Preview") -> PreviewCard(selectionState)
      └── CelComposable: StatusFooter(statusText)
```

---

## 2. Top-Down File Organization

Every composable `.c` file should read **top-to-bottom** from highest-level composition to smallest leaf helper (and stay strictly `< 500` lines):

1. **Section 1 — Forward Declarations**: Prototypes for file-local sections and leaf helpers.
2. **Section 2 — Public Root `CelComposition` (or Entry `CelComposable`)**: Owns hoisted `cel_state`, handles `cel_connect` / `cel_subscribe` messages, provides `CelContext`, and delegates to mid-level sections.
3. **Section 3 — Mid-Level Sections**: Cohesive visual or logical regions.
4. **Section 4 — Leaf Helpers**: Smallest reusable rows, badges, or `CelTask` definitions.

---

## 3. Root Compositions & Typed `userData`

`CelComposition` supports both zero-parameter roots and typed instance-pointer roots (both emit the exact `void Name(void *userData)` ABI required by `CelRootFn`, avoiding undefined function-pointer casts):

```c
#include <cels/cels.h>

/* 1. Zero-parameter root (most common) */
CelComposition(DashboardRoot) {
    DashboardState *st = cel_state(DashboardState);
    DashboardBody(st);
}

/* 2. Typed userData root for per-instance host configuration */
typedef struct ViewportHostBind {
    uint32_t viewportId;
    float    dpiScale;
} ViewportHostBind;

CelComposition(ViewportRoot, const ViewportHostBind *, hostBind) {
    if (hostBind == NULL) { return; }
    ViewportHeader(hostBind->viewportId, hostBind->dpiScale);
}
```

Attach one or more roots to a session with distinct `CelId` keys:

```c
ViewportHostBind leftVp  = { .viewportId = 0u, .dpiScale = 1.0f };
ViewportHostBind rightVp = { .viewportId = 1u, .dpiScale = 2.0f };

Cel.Session.attachRoot(&session, CEL_ID("Vp_Left"),  ViewportRoot, &leftVp);
Cel.Session.attachRoot(&session, CEL_ID("Vp_Right"), ViewportRoot, &rightVp);
```

Re-calling `Cel.Session.attachRoot` with an already-mounted key updates `(rootFn, userData)` in place without destroying existing state cells. Call `Cel.Session.detachRoot(&session, CEL_ID("Vp_Right"))` to unmount a root and run all descendant `onDetach` hooks.

---

## 4. `CelComposable` & Automatic Parameter Memoization

`CelComposable` accepts `0` to `4` typed `(Type, name)` parameter pairs:

```c
/* 0 arguments */
CelComposable(DividerLine) {
    puts("----------------------------------------");
}

/* 1 argument */
CelComposable(SectionHeading, CelStr, title) {
    printf("== %.*s ==\n", CEL_STR_FMT(title));
}

/* 2 arguments */
CelComposable(MetricRow, CelStr, label, int32_t, value) {
    const CelStr text = CelString.format("%-18.*s : %d", CEL_STR_FMT(label), value);
    printf("%.*s\n", CEL_STR_FMT(text));
}
```

### How Parameter Skipping Works
Before running a `CelComposable` body, CELS packs its arguments into a zero-initialized struct and compares the bytes against the group's cached argument slot via `memcmp`:
- If all argument bytes match **and** no `cel_state` watched inside its subtree is dirty, CELS skips the composable and all of its children in **$O(1)$**.
- Pass lightweight value slices (`CelStr`, `CelBytes`), scalars, generational handles, or hoisted `const State *` pointers so `memcmp` equality accurately reflects input identity.

### Multi-File `.h` / `.c` Organization
Because `CelComposable(MetricRow, CelStr, label, int32_t, value)` emits a normal linkable C99 function `void MetricRow(CelStr label, int32_t value)`, multi-file modules declare standard C prototypes in headers:

```c
/* metric_row.h */
#ifndef METRIC_ROW_H
#define METRIC_ROW_H
#include <cels/cels.h>

void MetricRow(CelStr label, int32_t value);

#endif
```

---

## 5. Conditional Branches & Dynamic Lists (`cel_key`)

CELS tracks child groups positionally within each parent. Whenever mutually exclusive `if / else` or `switch` branches mount *different* child subtrees—or whenever a loop renders reorderable items—wrap each branch or item in **`cel_key(...)`**:

```c
CelComposable(DrawerContainer, const DrawerState *, drawer) {
    if (Cel.State.watch(drawer) == NULL) { return; }

    if (drawer->isExpanded) {
        cel_key(CEL_ID("Drawer_Expanded")) {
            ExpandedDrawerBody(drawer);
        }
    } else {
        cel_key(CEL_ID("Drawer_Collapsed")) {
            CollapsedDrawerRail();
        }
    }
}
```

For dynamic collections where items can insert, delete, or permute order, combine a base key with each item's stable ID via `CelKeyIndex`:

```c
CelComposable(TaskRowList, const TaskItem *, items, uint32_t, count) {
    for (uint32_t i = 0u; i < count; ++i) {
        cel_key(CelKeyIndex(CEL_ID("TaskRow"), items[i].stableId)) {
            TaskRowCard(items[i].stableId, items[i].title);
        }
    }
}
```

When items permute order, CELS relocates matching subtrees in-place via `session->reorderScratch` with zero heap allocations and preserves every child's `cel_remember` and `cel_state` memory.

> [!IMPORTANT]
> Never execute an early `return` from inside a `cel_key { ... }` or `CelProvider { ... }` block. Exit scope blocks naturally at `}` or via `break;` so the trailing `CelSessionExitGroup` step always balances the traversal stack.

---

## 6. Subtree Dependency Injection (`CelContext` & `CelProvider`)

To share theme tokens, formatting preferences, or subsystem handles across a subtree without threading extra parameters through intermediate composables, declare a `CelContext` (powered by `CelData`), provide a value-copied instance via `CelProvider`, and read it via `cel_context(Type)`:

```c
CelContext(UiTheme,
    (uint32_t, accentHex, 0x3B82F6u),
    (bool,     compact,   false)
);

CelComposable(AccentPill, CelStr, text) {
    const UiTheme *theme = cel_context(UiTheme);
    const uint32_t hex = (theme != NULL) ? theme->accentHex : 0x94A3B8u;
    printf("[#%06X %.*s]\n", hex, CEL_STR_FMT(text));
}

CelComposition(SettingsScreen) {
    CelProvider(UiTheme, .accentHex = 0x10B981u, .compact = true) {
        AccentPill(CelStr("ACTIVE"));

        /* Nested providers cleanly shadow outer providers for their subtree: */
        CelProvider(UiTheme, .accentHex = 0xF59E0Bu, .compact = true) {
            AccentPill(CelStr("WARNING"));
        }
    }
}
```

Because `CelProvider` copies the `UiTheme` struct directly into pinned slot memory, context pointers never dangle across C stack frames, and changing a provided field automatically invalidates the provider's subtree.

---

## Next Steps

- Proceed to [03. Reactive State Management](03-reactive-state.md) to master `CelData`-seeded `cel_state`, narrow leaf subscriptions with `Cel.State.watch(ptr)`, and staged `cel_mutate(ptr)` updates.
