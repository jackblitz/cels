# CELS Motion & Temporal Transition Specification

> **Header**: `include/cels/motion.h` (included automatically by `#include <cels/cels.h>`)  
> Mathematical models, easing curve equations, mid-flight retargeting continuity, damped harmonic ODE solutions, and zero-idle settling invariants.

---

## 1. Two-Tier Motion Architecture

CELS separates temporal presentation from authoritative `CelData` state across two clean architectural layers:

```
┌────────────────────────────────────────────────────────────────────────┐
│              Higher-Level Physical Motion Layer (ODE / Bézier)         │
│  - Damped Harmonic Springs (underdamped, critical, overdamped ODEs)    │
│  - C1 Velocity-Preserving Retargeting & Exponential Decay              │
│  - Parametric Cubic Bézier Solvers (Newton-Raphson root inversion)     │
└───────────────────────────────────┬────────────────────────────────────┘
                                    │ Built atop slot memory & session dtMs
┌───────────────────────────────────▼────────────────────────────────────┐
│               Core CELS 1.0 Primitive (<cels/motion.h>)                │
│  - cel_transition(target, .durationMs = ..., .curve = ...)             │
│  - 40-Byte Slot-Pinned CelTransitionState (zero heap allocations)      │
│  - Deterministic session->elapsedClockMs progression (zero wall clock) │
│  - 12 Pure-C99 Easing Curves (7th-order minimax sine; zero -lm link)   │
└────────────────────────────────────────────────────────────────────────┘
```

---

## 2. Standard Pure-C99 Easing Curves

An easing curve (`CelEasingFn`) maps normalized progress $t \in [0.0, 1.0]$ to an eased scalar $f(t) \in \mathbb{R}$ subject to boundary conditions $f(0) = 0.0$ and $f(1) = 1.0$:

```c
typedef float (*CelEasingFn)(float t);
```

### 2.1 Algebraic Formulations & Boundary Derivatives

| Curve Constant | Function $f(t)$ for $t \in [0, 1]$ | $\dot{f}(0)$ | $\dot{f}(1)$ |
| :--- | :--- | :---: | :---: |
| **`CEL_EASE_LINEAR`** | $f(t) = t$ | $1$ | $1$ |
| **`CEL_EASE_IN_QUAD`** | $f(t) = t^2$ | $0$ | $2$ |
| **`CEL_EASE_OUT_QUAD`** *(Default)* | $f(t) = 1 - (1 - t)^2 = t(2 - t)$ | $2$ | $0$ |
| **`CEL_EASE_IN_OUT_QUAD`** | $f(t) = \begin{cases} 2t^2 & t < 0.5 \\ 1 - \frac{(-2t + 2)^2}{2} & t \ge 0.5 \end{cases}$ | $0$ | $0$ |
| **`CEL_EASE_IN_CUBIC`** | $f(t) = t^3$ | $0$ | $3$ |
| **`CEL_EASE_OUT_CUBIC`** | $f(t) = 1 - (1 - t)^3$ | $3$ | $0$ |
| **`CEL_EASE_IN_OUT_CUBIC`** | $f(t) = \begin{cases} 4t^3 & t < 0.5 \\ 1 - \frac{(-2t + 2)^3}{2} & t \ge 0.5 \end{cases}$ | $0$ | $0$ |
| **`CEL_EASE_IN_SINE`** | $f(t) = 1 - \cos\left(\frac{t \pi}{2}\right)$ | $0$ | $\frac{\pi}{2} \approx 1.571$ |
| **`CEL_EASE_OUT_SINE`** | $f(t) = \sin\left(\frac{t \pi}{2}\right)$ | $\frac{\pi}{2} \approx 1.571$ | $0$ |
| **`CEL_EASE_IN_OUT_SINE`** | $f(t) = \frac{1}{2}\left(1 - \cos(\pi t)\right)$ | $0$ | $0$ |
| **`CEL_EASE_OUT_BACK`** | $f(t) = 1 + c_3(t - 1)^3 + c_1(t - 1)^2$, $c_1 = 1.70158$, $c_3 = c_1 + 1$ | $c_1 + 3c_3$ | $0$ |
| **`CEL_EASE_OUT_BOUNCE`** | Piecewise 4-lobe parabolic rebound ($n_1 = 7.5625$, $d_1 = 2.75$) | $0$ | $0$ |

#### Pure-C99 Sinusoidal Evaluation (Zero `-lm` Dependency)
`CelEaseInSine`, `CelEaseOutSine`, and `CelEaseInOutSine` evaluate $\sin(\theta)$ on $\theta \in [0, \pi/2]$ via an odd 7th-order minimax polynomial ($< 1.5 \times 10^{-7}$ maximum error with exact `0.0f` and `1.0f` endpoints), keeping `libcels.a` 100% independent of `<math.h>` and `-lm` on freestanding targets.

#### Piecewise `CEL_EASE_OUT_BOUNCE` Equation
With $n_1 = 7.5625$ and $d_1 = 2.75$:

$$f(t) = \begin{cases}
n_1 t^2 & t < \frac{1}{d_1} \\
n_1 \left(t - \frac{1.5}{d_1}\right)^2 + 0.75 & t < \frac{2}{d_1} \\
n_1 \left(t - \frac{2.25}{d_1}\right)^2 + 0.9375 & t < \frac{2.5}{d_1} \\
n_1 \left(t - \frac{2.625}{d_1}\right)^2 + 0.984375 & \text{otherwise}
\end{cases}$$

---

## 3. Deterministic `cel_transition` Mechanics

### 3.1 Slot-Pinned `CelTransitionState` (40 Bytes)

```c
typedef struct CelTransitionArgs {
    CelEasingFn curve;      /* Default: CelEaseOutQuad */
    uint32_t    durationMs; /* Default: 200u (0u -> instant snap) */
    uint32_t    _pad0;
} CelTransitionArgs;

typedef struct CelTransitionState {
    double      startClockMs;  /* Session virtual clock when segment began (8 B) */
    CelEasingFn curve;         /* Active easing function pointer           (8 B) */
    float       current;       /* Latest evaluated scalar                  (4 B) */
    float       startVal;      /* Segment starting baseline                (4 B) */
    float       targetVal;     /* Segment destination value                (4 B) */
    uint32_t    durationMs;    /* Segment duration in milliseconds         (4 B) */
    bool        isInitialized; /* True after initial mount snap            (1 B) */
    bool        isSettled;     /* True when converged at 0% idle           (1 B) */
    uint8_t     _pad0[6];      /* Explicit padding -> 40 bytes             (6 B) */
} CelTransitionState;
```

### 3.2 Virtual-Clock Interpolation Step

Given `t_now = session->elapsedClockMs` (advanced deterministically by `Cel.Session.step(&session, dtMs)`):

1. **Initial Mount (`!state->isInitialized`)**: Snaps immediately (`current = startVal = targetVal = target`, `isSettled = true`) so freshly mounted views do not sweep in from `0.0f` unless authored to do so.
2. **Normalized Progress** (for `durationMs > 0`):
   $$\tau = \operatorname{clamp}\left(\frac{t_{\text{now}} - t_{\text{start}}}{\Delta t}, 0.0, 1.0\right)$$
3. **Evaluated Scalar**:
   $$x(t_{\text{now}}) = x_{\text{start}} + (x_{\text{target}} - x_{\text{start}}) \cdot f(\tau)$$

### 3.3 In-Flight Retargeting ($C^0$ Positional Continuity)

Whenever `target != state->targetVal`:
1. The current interpolated position $x(t_{\text{now}})$ is committed as the new baseline: $x_{\text{start}} \leftarrow x(t_{\text{now}})$.
2. The segment timer resets to the current virtual clock: $t_{\text{start}} \leftarrow t_{\text{now}}$.
3. The new target is latched: $x_{\text{target}} \leftarrow \text{target}$, `isSettled = false`.

This guarantees **$C^0$ positional continuity** across arbitrarily rapid target updates with zero visual popping.

---

## 4. Analytical Damped Harmonic Springs ($C^1$ Velocity Continuity)

Higher-level spring primitives built atop CELS slot memory model a second-order damped harmonic oscillator with mass $m > 0$, stiffness $k > 0$, and viscous damping $c \ge 0$:

$$m \frac{d^2 x}{dt^2} + c \frac{dx}{dt} + k(x - x_{\text{target}}) = 0$$

With displacement $y(t) = x(t) - x_{\text{target}}$, natural frequency $\omega_0 = \sqrt{k / m}$, and damping ratio $\zeta = \frac{c}{2\sqrt{km}}$, closed-form analytical evaluation avoids Euler integration instability across any `dtMs`:

- **Underdamped ($\zeta < 1.0$, $\omega_d = \omega_0\sqrt{1 - \zeta^2}$)**:
  $$x(t) = x_{\text{target}} + e^{-\zeta\omega_0 t}\left(c_1 \cos(\omega_d t) + c_2 \sin(\omega_d t)\right), \quad c_1 = y_0,\; c_2 = \frac{v_0 + \zeta\omega_0 y_0}{\omega_d}$$
- **Critically Damped ($\zeta = 1.0$, fastest non-oscillating convergence)**:
  $$x(t) = x_{\text{target}} + e^{-\omega_0 t}(c_1 + c_2 t), \quad c_1 = y_0,\; c_2 = v_0 + \omega_0 y_0$$
- **Overdamped ($\zeta > 1.0$, $\lambda_{1,2} = -\omega_0(\zeta \mp \sqrt{\zeta^2 - 1})$)**:
  $$x(t) = x_{\text{target}} + c_1 e^{\lambda_1 t} + c_2 e^{\lambda_2 t}, \quad c_1 = \frac{v_0 - \lambda_2 y_0}{\lambda_1 - \lambda_2},\; c_2 = \frac{\lambda_1 y_0 - v_0}{\lambda_1 - \lambda_2}$$

Retargeting preserves both instantaneous position $x(t_r)$ and instantaneous velocity $v(t_r)$ into $(y_0, v_0)$, achieving **$C^1$ velocity continuity**.

---

## 5. Frame-Rate-Independent Exponential Smoothing & Cubic Bézier

### 5.1 Exponential Decay
First-order smoothing ($\frac{dx}{dt} = -\lambda(x - x_{\text{target}})$, half-life $t_{1/2} = \frac{\ln 2}{\lambda}$) integrates exactly over arbitrary frame step $\Delta t$:

$$x(t + \Delta t) = x_{\text{target}} + \left(x(t) - x_{\text{target}}\right)e^{-\lambda \Delta t}$$

### 5.2 Parametric Cubic Bézier (`cubic-bezier(x1, y1, x2, y2)`)
With $P_0 = (0,0)$, $P_1 = (x_1, y_1)$, $P_2 = (x_2, y_2)$, $P_3 = (1,1)$:

$$x(u) = 3(1 - u)^2 u x_1 + 3(1 - u)u^2 x_2 + u^3, \qquad y(u) = 3(1 - u)^2 u y_1 + 3(1 - u)u^2 y_2 + u^3$$

Given normalized time $t \in [0, 1]$, 4–6 Newton-Raphson iterations $u_{k+1} = u_k - \frac{x(u_k) - t}{x'(u_k)}$ from $u_0 = t$ solve $x(u) = t$ to $< 10^{-6}$, yielding $f(t) = y(u)$.

---

## 6. Settling Thresholds & The Zero-Idle Invariant

| Quantity | Recommended Threshold | Purpose |
| :--- | :---: | :--- |
| **Displacement ($\varepsilon_x$)** | $10^{-4} \sim 10^{-3}$ | Sub-pixel / sub-gauge perceptual convergence |
| **Velocity ($\varepsilon_v$)** *(Springs)* | $10^{-3}\text{ units/s}$ | Kinetic rest threshold preventing micro-oscillation |

1. **Active Convergence**: While `!state->isSettled`, `CelTransitionStep` queues `groupKey` into the session's next-step invalidation list so the owning `CelComposable` re-evaluates on the next `Cel.Session.step(&session, dtMs)`.
2. **Exact Snap & Idle**: Once $\tau \ge 1.0$ (or $|x - x_{\text{target}}| < \varepsilon_x$), `state->current` snaps to exact `targetVal`, `state->isSettled` becomes `true`, and group invalidation ceases—allowing `Cel.Session.needsStep(&session)` to return `false` with **0% idle CPU overhead**.
