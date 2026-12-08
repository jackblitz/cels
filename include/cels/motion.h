/** @file motion.h
 * @brief Pure-C99 easing curves (zero -lm dependency) and deterministic
 *        session-dtMs-driven cel_transition(target, ...) scalar convergence.
 */
#ifndef CELS_MOTION_H
#define CELS_MOTION_H

#include <stdbool.h>
#include <stdint.h>
#include "cels/base/platform.h"
#include "cels/session.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef float (*CelEasingFn)(float t);
typedef CelEasingFn CelEaseCurve;

float CelEaseLinear(float t);
float CelEaseInQuad(float t);
float CelEaseOutQuad(float t);
float CelEaseInOutQuad(float t);
float CelEaseInCubic(float t);
float CelEaseOutCubic(float t);
float CelEaseInOutCubic(float t);
float CelEaseInSine(float t);
float CelEaseOutSine(float t);
float CelEaseInOutSine(float t);
float CelEaseOutBack(float t);
float CelEaseOutBounce(float t);
float CelEaseSpring(float t);

#define CEL_EASE_LINEAR       CelEaseLinear
#define CEL_EASE_IN_QUAD      CelEaseInQuad
#define CEL_EASE_OUT_QUAD     CelEaseOutQuad
#define CEL_EASE_IN_OUT_QUAD  CelEaseInOutQuad
#define CEL_EASE_IN_CUBIC     CelEaseInCubic
#define CEL_EASE_OUT_CUBIC    CelEaseOutCubic
#define CEL_EASE_IN_OUT_CUBIC CelEaseInOutCubic
#define CEL_EASE_IN_SINE      CelEaseInSine
#define CEL_EASE_OUT_SINE     CelEaseOutSine
#define CEL_EASE_IN_OUT_SINE  CelEaseInOutSine
#define CEL_EASE_OUT_BACK     CelEaseOutBack
#define CEL_EASE_OUT_BOUNCE   CelEaseOutBounce
#define CEL_EASE_SPRING       CelEaseSpring

typedef struct CelTransitionArgs {
    CelEasingFn curve;      /* Default: CelEaseOutQuad                       */
    uint32_t    durationMs; /* Default: 200u (explicit 0u -> instant snap)   */
    uint32_t    delayMs;    /* Default: 0u                                   */
} CelTransitionArgs;

typedef struct CelTransitionState {
    double      startClockMs;  /* Session virtual clock when segment started */
    CelEasingFn curve;         /* Active easing curve                        */
    float       current;       /* Current interpolated scalar                */
    float       startVal;      /* Value at startClockMs                      */
    float       targetVal;     /* Destination value                          */
    uint32_t    durationMs;    /* Segment duration in ms                     */
    uint32_t    delayMs;       /* Optional start delay in ms                 */
    bool        isInitialized; /* True after initial mount snap              */
    bool        isSettled;     /* True when converged and 0% idle            */
    uint8_t     _pad0[2];      /* Explicit padding -> 40 bytes               */
} CelTransitionState;

CEL_STATIC_ASSERT(sizeof(CelTransitionState) == 40u, cel_transition_state_size_40);

float CelTransitionStep(
    CelSession         *session,
    CelTransitionState *state,
    CelId               groupId,
    float               target,
    CelTransitionArgs   args);

#ifdef __cplusplus
} /* extern "C" */
#endif

#define _CEL_TRANSITION_0(target) \
    CelTransitionStep( \
        CelSessionCurrent(), \
        (CelTransitionState *)_CelSessionResolveSlot( \
            CelSessionCurrent(), CEL_ID("CelTransitionState"), \
            sizeof(CelTransitionState), NULL, NULL, NULL), \
        _CelSessionCurrentGroupId(CelSessionCurrent()), \
        (float)(target), \
        CEL_LITERAL(CelTransitionArgs, CelEaseOutQuad, 200u, 0u))

#define _CEL_TRANSITION_1(target, ...) \
    CelTransitionStep( \
        CelSessionCurrent(), \
        (CelTransitionState *)_CelSessionResolveSlot( \
            CelSessionCurrent(), CEL_ID("CelTransitionState"), \
            sizeof(CelTransitionState), NULL, NULL, NULL), \
        _CelSessionCurrentGroupId(CelSessionCurrent()), \
        (float)(target), \
        CEL_OVERRIDE_INIT(CelTransitionArgs, .curve = CelEaseOutQuad, .durationMs = 200u, .delayMs = 0u, __VA_ARGS__))

#define cel_transition(...) \
    CEL_PP_CAT(_CEL_TRANSITION_, CEL_PP_HAS_COMMA(__VA_ARGS__))(__VA_ARGS__)

#endif /* CELS_MOTION_H */
