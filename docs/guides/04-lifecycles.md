# 04. Resource Lifecycles (`onAttach`, `onDetach` & `CelLifecycle`)

Managing native resources—GPU buffers, audio voices, file descriptors, sockets, or registered external handles—inside conditional UIs is notoriously bug-prone when acquisition and teardown are scattered across manual callbacks.

CELS 1.0 binds resource lifetimes directly to **slot-table topology**: when a composable enters the active tree, its attach hook runs once; when its branch is pruned or the session drops, its detach hooks execute in **strict reverse (LIFO) order**.

---

## 1. The Four Zone-4 Lifecycle Clauses

Inside any `CelComposable`, `CelComposition`, or `CelLifecycle` body, four scoped Zone-4 clauses are available:

| Clause | Execution Phase | Frequency & Ordering |
| :--- | :--- | :--- |
| **`onAttach { ... }`** | Initial group mount (`CEL_LIFECYCLE_ATTACH`) | Runs **once** when the group first enters the slot table (top-down). |
| **`onEnter { ... }`** | Every active body evaluation (`CEL_LIFECYCLE_ENTER`) | Runs on initial mount **and** on every subsequent dirty re-evaluation. |
| **`onExit(childCount) { ... }`** | Group exit (`CEL_LIFECYCLE_EXIT`) | Runs immediately after children finish evaluating; binds `uint32_t childCount` to the direct child group count. |
| **`onDetach { ... }`** | Group prune or session drop (`CEL_LIFECYCLE_DETACH`) | Runs **once** on unmount in **strict LIFO order** (children before parents). |

> [!NOTE]
> Because CELS uses camelCase `onAttach`, `onEnter`, `onExit(n)`, and `onDetach` (validated at runtime against the active lifecycle context), including `<stdlib.h>` and calling `exit(0)` in the same translation unit never collides with preprocessor macros.

---

## 2. Inline Lifecycle Clauses Inside `CelComposable`

For component-specific setup and cleanup, write `onAttach` and `onDetach` directly inside the `CelComposable` body:

```c
#include <cels/cels.h>
#include <stdio.h>

CelData(BadgeMountedSignal,
    (uint32_t, badgeId, 101u)
);

CelComposable(ConnectionBadge, CelStr, endpoint) {
    onAttach {
        printf("[Attach] Mounted badge for %.*s\n", CEL_STR_FMT(endpoint));
        cel_signal(BadgeMountedSignal, .badgeId = 101u);
    }

    onExit(directChildren) {
        (void)directChildren;
    }

    onDetach {
        printf("[Detach] Unmounted badge for %.*s\n", CEL_STR_FMT(endpoint));
    }

    printf("Status: ONLINE (%.*s)\n", CEL_STR_FMT(endpoint));
}
```

 Notice that `CelComposable` preserves its memoized arguments (`endpoint`) in its pinned slot, so `endpoint` remains valid and accessible when `onExit` and `onDetach` execute on unmount!

---

## 3. Reusable Lifecycle Controllers (`CelLifecycle` & `cel_lifecycle`)

When multiple composables share the same resource management contract (for example, acquiring and releasing an audio voice or GPU buffer handle), extract a reusable `CelLifecycle` controller and bind it with `cel_lifecycle`:

```c
typedef struct AudioVoiceHandle {
    uint32_t voiceId;
    CelStr   clipName;
} AudioVoiceHandle;

CelLifecycle(AudioVoiceLifecycle, AudioVoiceHandle, voice) {
    onAttach {
        printf("[Audio] Acquire voice #%u (%.*s)\n",
               voice.voiceId, CEL_STR_FMT(voice.clipName));
    }
    onDetach {
        printf("[Audio] Release voice #%u\n", voice.voiceId);
    }
}

CelComposable(AmbientEmitter, uint32_t, voiceId, CelStr, clipName) {
    const AudioVoiceHandle handle = { .voiceId = voiceId, .clipName = clipName };
    cel_lifecycle(AudioVoiceLifecycle, handle);
}
```

When mounted conditionally inside a keyed branch:

```c
CelComposable(ZoneAudioController, bool, windEnabled) {
    if (windEnabled) {
        cel_key(CEL_ID("Audio_WindEmitter")) {
            AmbientEmitter(7u, CelStr("wind_loop.ogg"));
        }
    }
}
```

1. `windEnabled == true` (first pass): `AmbientEmitter` mounts and `onAttach` acquires voice `#7`.
2. `windEnabled == true` (steady state): `AmbientEmitter` skips in $O(1)$; `onAttach` does **not** re-run.
3. `windEnabled == false`: `CelPruneSubtree` prunes `Audio_WindEmitter` and immediately invokes `onDetach` to release voice `#7`.

---

## 4. Strict Reverse-Order (LIFO) Destruction Guarantee

Whenever a subtree or multiple hooks within the same composable unmount, CELS fires `onDetach` callbacks in **strict Last-In, First-Out (LIFO) order**:

```c
CelComposable(GpuPreviewSurface, uint32_t, texId, uint32_t, pipelineId) {
    cel_lifecycle(GpuTextureLifecycle,  texId);      /* Mounted 1st -> Detached 2nd */
    cel_lifecycle(GpuPipelineLifecycle, pipelineId); /* Mounted 2nd -> Detached 1st */
}
```

Likewise, if `ParentPanel` mounts `ChildCanvas`, pruning `ParentPanel` always detaches `ChildCanvas` **before** `ParentPanel`—guaranteeing dependent child resources never outlive their parent context.

---

## 5. Non-Destructive Refresh via `Cel.Session.invalidateAll`

When an external engine host reloads code or switches global resources in place, calling `Cel.Session.invalidateAll(&session)` marks every mounted group dirty **without** setting `CEL_GROUP_FLAG_FRESH_MOUNT`:
- `onAttach` does **not** re-run (existing state and resources stay alive).
- `CelSessionBindLifecycle` refreshes `onExit` and `onDetach` function pointers to the latest code addresses during the next `Cel.Session.step`.

---

## 6. Best Practices & Pitfalls

- **Always Pair Acquisition & Teardown**: Never open an OS file, socket, or external handle in a composable body without releasing it in `onDetach` (or `cel_remember(..., onDestroy)`).
- **Keep Destructors `NULL`- and Zero-Safe**: Handle `{0}` / `0u` uninitialized handles as safe no-ops inside `onDetach` so partial initialization paths clean up safely.
- **Wrap Conditional Lifecycle Subtrees in `cel_key`**: Always enclose conditional child subtrees in `cel_key(CEL_ID(...))` so structural pruning triggers `onDetach` deterministically.

---

## Next Steps

- Continue to [05. Tasks & Cooperative Coroutines](05-tasks-and-coroutines.md) to write multi-step asynchronous workflows with `CelTask`, `cel_wait`, and `cel_await`.
