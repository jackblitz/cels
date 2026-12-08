/** @file transition_state.h
 * @brief Authoritative gauge state and damage/heal signal contracts for cel_example_transition.
 */
#ifndef CELS_EXAMPLE_TRANSITION_STATE_H
#define CELS_EXAMPLE_TRANSITION_STATE_H

#include <cels/cels.h>

/** Hoisted authoritative gauge targets interpolated declaratively via `cel_transition`. */
CelData(GaugeState,
    (float,    targetHealth,  100.0f),
    (float,    targetShield,  100.0f),
    (float,    maxGauge,      100.0f),
    (uint32_t, retargetCount, 0u),
    (bool,     isAlive,       true)
);

/** Tier-1 damage / heal command signal supporting smooth mid-flight retargeting. */
CelData(GaugeDeltaSignal,
    (float, healthDelta, 0.0f),
    (float, shieldDelta, 0.0f)
);

#endif /* CELS_EXAMPLE_TRANSITION_STATE_H */
