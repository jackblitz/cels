# 06. Transitions & Declarative Motion (`cel_transition`)

Traditional UI and game toolkits force developers to manage mutable tween objects, timeline handles, and manual delta-time accumulators. CELS 1.0 replaces imperative tweening with **declarative scalar convergence (`cel_transition`)**: your `CelData` state remains instantaneous and authoritative, while the leaf `CelComposable` declares how its visual projection eases toward that target.

---

## 1. Authoritative State vs. Visual Projection

```
┌────────────────────────────────────────────────────────────────┐
│  AUTHORITATIVE STATE (CelData)                                 │
│  gauge->currentHealth changes instantaneously: 100.0 -> 40.0   │
└───────────────────────────────┬────────────────────────────────┘
                                │ target scalar
┌───────────────────────────────▼────────────────────────────────┐
│  VISUAL PROJECTION (cel_transition)                            │
│  visualHealth interpolates via session dtMs:                   │
│  100.0 ──[ .durationMs = 400u, .curve = CEL_EASE_OUT_QUAD ]─► 40.0 │
└────────────────────────────────────────────────────────────────┘
```

Gameplay and business rules always test authoritative fields (`gauge->currentHealth <= 0.0f`), never visual transition values.

---

## 2. Using `cel_transition` with Named Options

Call `cel_transition` inside any active `CelComposable`:

```c
#include <cels/cels.h>
#include <stdio.h>

CelData(PlayerGaugeState,
    (float, currentHealth, 100.0f),
    (float, maxHealth,     100.0f),
    (bool,  isAlive,       true)
);

CelComposable(HealthBarHud, const PlayerGaugeState *, gauge) {
    if (Cel.State.watch(gauge) == NULL) {
        return;
    }

    /* Default 200 ms CEL_EASE_OUT_QUAD transition: */
    const float quickAlpha = cel_transition(gauge->isAlive ? 1.0f : 0.35f);

    /* Explicit named kwargs (.durationMs = 0u is preserved as an instant snap!): */
    const float visualHealth = cel_transition(gauge->currentHealth,
        .durationMs = 400u,
        .curve      = CEL_EASE_OUT_QUAD
    );

    const CelStr line = CelString.format(
        "HP: %5.1f / %5.1f (auth=%.1f, alpha=%.2f)",
        visualHealth, gauge->maxHealth, gauge->currentHealth, quickAlpha
    );
    printf("%.*s\n", CEL_STR_FMT(line));
}
```

### Deterministic `dtMs` Progression
`cel_transition` reads the session's virtual clock (`session->elapsedClockMs`), advanced strictly by `Cel.Session.step(&session, dtMs)` or `Cel.Engine.step(&engine, dtMs)`. Stepping `10` frames of `40.0f` ms advances a `400u` ms transition to exact completion in headless unit tests with zero wall-clock jitter.

---

## 3. Mid-Flight Retargeting ($C^0$ Continuity)

If the target value changes while a transition is still in flight, `cel_transition` never pops or restarts from an outdated baseline:

1. At $t = 0\text{ ms}$, target changes `100.0 -> 40.0`.
2. At $t = 200\text{ ms}$, `visualHealth` has eased to `55.0`, and target drops again `40.0 -> 10.0`.
3. `cel_transition` captures `55.0` as the new `startVal`, resets `startClockMs = elapsedClockMs`, and eases smoothly from `55.0` toward `10.0`.

---

## 4. Zero Allocations & 0% CPU Idle Guarantee

1. **Slot-Pinned State**: `CelTransitionState` (40 bytes, explicitly padded) lives directly inside the composable's nonmoving `dataArena` slot—zero `malloc` or `free` calls ever occur.
2. **Automatic Active Re-Queuing**: While `!isSettled`, `cel_transition` invalidates its owning group for the next `step`.
3. **0% Idle When Settled**: Once converged within epsilon (`elapsed >= durationMs`), `cel_transition` snaps to exact `targetVal`, marks `isSettled = true`, and stops invalidating—allowing `Cel.Session.needsStep(&session)` to drop back to `false`.

---

## 5. Built-In Pure-C99 Easing Curves (Zero `-lm`)

All 12 built-in curves are implemented in pure ISO C99 (using a 7th-order minimax polynomial for sinusoidal curves so freestanding builds do not even link `-lm`):

| Curve Constant | Mathematical Feel | Typical UI / HUD Use Case |
| :--- | :--- | :--- |
| `CEL_EASE_LINEAR` | Constant velocity ($t$) | Progress meters, linear sweeps |
| `CEL_EASE_IN_QUAD` | Gentle acceleration ($t^2$) | Dismissing cards, exiting overlays |
| `CEL_EASE_OUT_QUAD` *(Default)* | Gentle deceleration ($t(2 - t)$) | HUD gauges, hover highlights, sliders |
| `CEL_EASE_IN_OUT_QUAD` | Symmetric quadratic S-curve | Panel resizing, tab indicators |
| `CEL_EASE_IN_CUBIC` | Crisp acceleration ($t^3$) | Rapid dismissals |
| `CEL_EASE_OUT_CUBIC` | Crisp deceleration ($1 - (1 - t)^3$) | Drawers, modal sheets, camera zoom |
| `CEL_EASE_IN_OUT_CUBIC` | Steep cubic S-curve | Full-view transitions |
| `CEL_EASE_IN_SINE` | Soft sinusoidal ease-in | Subtle ambient fades |
| `CEL_EASE_OUT_SINE` | Soft sinusoidal ease-out | Gentle opacity transitions |
| `CEL_EASE_IN_OUT_SINE` | Symmetric sinusoidal wave | Breathing indicators |
| `CEL_EASE_OUT_BACK` | Decelerates with slight overshoot | Badges, callout popups |
| `CEL_EASE_OUT_BOUNCE` | Piecewise parabolic rebound | Drop impacts, alert counters |

Any custom function matching `float (*CelEasingFn)(float t)` ($f(0) = 0$, $f(1) = 1$) can also be passed to `.curve = MyCustomCurve`. For full equations and derivative proofs, see [Motion & Temporal Transition Specification](../reference/motion-spec.md).

---

## Next Steps

- Continue to [07. C99 Ergonomics, Scoped Arenas & Data Reflection](07-c99-ergonomics-arenas-and-data.md) to explore `CelArena`, `CelString.format`, `CelData`, `CelSlotPool`, `CelError`, `<cels/cels.hpp>`, and in-memory state migration.
