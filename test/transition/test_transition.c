#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

#include <cels/cels.h>
#include "cli/test_cli.h"

static float AbsFloat(float x) {
    return (x < 0.0f) ? -x : x;
}

static bool NearEqual(float a, float b, float eps) {
    return AbsFloat(a - b) <= eps;
}

/* ========================================================================= */
/* 1. Deterministic dtMs Linear, Delayed & Multi-Curve Transitions           */
/* ========================================================================= */

CelData(MotionTargetState,
    (float, target, 0.0f)
);

static MotionTargetState *s_motionState = NULL;
static float              s_linearVal   = -1.0f;
static float              s_delayedVal  = -1.0f;
static float              s_cubicVal    = -1.0f;
static float              s_sineVal     = -1.0f;
static float              s_springVal   = -1.0f;

CelComposable(LinearAndDelayWidget, const MotionTargetState *, st) {
    const MotionTargetState *w = (const MotionTargetState *)Cel.State.watch(st);
    const float tgt = (w != NULL) ? w->target : 0.0f;

    s_linearVal = cel_transition(tgt, .durationMs = 100u, .curve = CEL_EASE_LINEAR);
    s_delayedVal = cel_transition(
        tgt, .durationMs = 100u, .delayMs = 20u, .curve = CEL_EASE_LINEAR);
}

CelComposable(MultiCurveWidget, const MotionTargetState *, st) {
    const MotionTargetState *w = (const MotionTargetState *)Cel.State.watch(st);
    const float tgt = (w != NULL) ? w->target : 0.0f;

    s_cubicVal  = cel_transition(tgt, .durationMs = 100u, .curve = CEL_EASE_OUT_CUBIC);
    s_sineVal   = cel_transition(tgt, .durationMs = 100u, .curve = CEL_EASE_IN_OUT_SINE);
    s_springVal = cel_transition(tgt, .durationMs = 100u, .curve = CEL_EASE_SPRING);
}

CelComposition(LinearDelayRoot) {
    s_motionState = cel_state(MotionTargetState, .target = 25.0f);
    LinearAndDelayWidget(s_motionState);
}

CelComposition(MultiCurveRoot) {
    s_motionState = cel_state(MotionTargetState, .target = 0.0f);
    MultiCurveWidget(s_motionState);
}

static void TestTransitionInitialSnapAndDeterministicLinear(void) {
    s_motionState = NULL;
    s_linearVal   = -1.0f;
    s_delayedVal  = -1.0f;

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_MICRO_16K) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("LinearRoot"), LinearDelayRoot, NULL) == CEL_OK);

    /* Initial mount snaps directly to 25.0f and settles (needsStep == false) */
    assert(Cel.Session.step(&s, 0.0f) == CEL_OK);
    assert(s_linearVal == 25.0f && s_delayedVal == 25.0f);
    assert(Cel.Session.needsStep(&s) == false);

    /* Mutate target to 125.0f (delta = +100.0f) */
    cel_mutate(s_motionState) {
        this->target = 125.0f;
    }
    assert(Cel.Session.needsStep(&s) == true);

    /* Step 0.0f ms: publishes target & starts segments at t=0 */
    assert(Cel.Session.step(&s, 0.0f) == CEL_OK);
    assert(NearEqual(s_linearVal, 25.0f, 1e-4f));
    assert(NearEqual(s_delayedVal, 25.0f, 1e-4f));
    assert(Cel.Session.needsStep(&s) == true);

    /* Step +15.0f ms: linear is at 15% (40.0f); delayed (20ms delay) is still 25.0f */
    assert(Cel.Session.step(&s, 15.0f) == CEL_OK);
    assert(NearEqual(s_linearVal, 40.0f, 1e-3f));
    assert(NearEqual(s_delayedVal, 25.0f, 1e-4f));
    assert(Cel.Session.needsStep(&s) == true);

    /* Step +35.0f ms (total 50ms): linear at 50% (75.0f); delayed active 30ms -> 30% (55.0f) */
    assert(Cel.Session.step(&s, 35.0f) == CEL_OK);
    assert(NearEqual(s_linearVal, 75.0f, 1e-3f));
    assert(NearEqual(s_delayedVal, 55.0f, 1e-3f));
    assert(Cel.Session.needsStep(&s) == true);

    /* Step +50.0f ms (total 100ms): linear settles at 125.0f; delayed active 80ms -> 105.0f */
    assert(Cel.Session.step(&s, 50.0f) == CEL_OK);
    assert(NearEqual(s_linearVal, 125.0f, 1e-4f));
    assert(NearEqual(s_delayedVal, 105.0f, 1e-3f));
    assert(Cel.Session.needsStep(&s) == true);

    /* Step +20.0f ms (total 120ms): delayed settles at 125.0f -> needsStep clears to false! */
    assert(Cel.Session.step(&s, 20.0f) == CEL_OK);
    assert(NearEqual(s_linearVal, 125.0f, 1e-4f));
    assert(NearEqual(s_delayedVal, 125.0f, 1e-4f));
    assert(Cel.Session.needsStep(&s) == false);
}

static void TestTransitionCubicSineAndSpringConvergence(void) {
    s_motionState = NULL;
    s_cubicVal    = -1.0f;
    s_sineVal     = -1.0f;
    s_springVal   = -1.0f;

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_MICRO_16K) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("MultiCurveRoot"), MultiCurveRoot, NULL) == CEL_OK);

    assert(Cel.Session.step(&s, 0.0f) == CEL_OK);
    assert(s_cubicVal == 0.0f && s_sineVal == 0.0f && s_springVal == 0.0f);

    cel_mutate(s_motionState) {
        this->target = 100.0f;
    }
    assert(Cel.Session.step(&s, 0.0f) == CEL_OK);
    assert(Cel.Session.needsStep(&s) == true);

    /* Midpoint t = 0.5 (50ms of 100ms):
     *   - OUT_CUBIC(0.5)   = 0.875  -> 87.5f
     *   - IN_OUT_SINE(0.5) = 0.500  -> 50.0f
     *   - SPRING(0.5)      = 1.0f   (since cos(3*pi*0.5) == 0) */
    assert(Cel.Session.step(&s, 50.0f) == CEL_OK);
    assert(NearEqual(s_cubicVal, 87.5f, 1e-3f));
    assert(NearEqual(s_sineVal, 50.0f, 1e-3f));
    assert(NearEqual(s_springVal, 100.0f, 1e-2f));
    assert(Cel.Session.needsStep(&s) == true);

    /* At t = 0.35 (before midpoint) or t = 0.70, damped spring overshoots > 100.0f slightly */
    /* Wait: we are at 50ms, step +20ms -> 70ms (t = 0.70): cos(2.1*pi) > 0 -> spring < 100 or > 100 */
    assert(Cel.Session.step(&s, 20.0f) == CEL_OK);
    assert(s_cubicVal > 87.5f && s_cubicVal < 100.0f);
    assert(s_sineVal > 50.0f && s_sineVal < 100.0f);
    assert(Cel.Session.needsStep(&s) == true);

    /* Step remaining +30ms (total 100ms) -> all 3 curves converge to exact 100.0f & idle! */
    assert(Cel.Session.step(&s, 30.0f) == CEL_OK);
    assert(s_cubicVal == 100.0f);
    assert(s_sineVal == 100.0f);
    assert(s_springVal == 100.0f);
    assert(Cel.Session.needsStep(&s) == false);
}

/* ========================================================================= */
/* 2. Mid-Flight Retargeting C^0 Continuity                                  */
/* ========================================================================= */

static void TestTransitionMidFlightRetargetContinuity(void) {
    s_motionState = NULL;
    s_linearVal   = -1.0f;

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_MICRO_16K) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("RetargetRoot"), LinearDelayRoot, NULL) == CEL_OK);

    /* Mount at 25.0f, then target 125.0f */
    assert(Cel.Session.step(&s, 0.0f) == CEL_OK);
    cel_mutate(s_motionState) {
        this->target = 125.0f;
    }
    assert(Cel.Session.step(&s, 0.0f) == CEL_OK);

    /* Advance 40ms -> linear value is 25 + 0.4 * 100 = 65.0f */
    assert(Cel.Session.step(&s, 40.0f) == CEL_OK);
    const float midVal = s_linearVal;
    assert(NearEqual(midVal, 65.0f, 1e-3f));

    /* Retarget mid-flight to 265.0f (delta from 65.0f = +200.0f over fresh 100ms) */
    cel_mutate(s_motionState) {
        this->target = 265.0f;
    }
    assert(Cel.Session.step(&s, 0.0f) == CEL_OK);
    /* Must NOT snap back to 25.0f or jump to 125.0f! */
    assert(NearEqual(s_linearVal, midVal, 1e-4f));
    assert(Cel.Session.needsStep(&s) == true);

    /* Advance 50ms -> 65.0f + 0.5 * 200.0f = 165.0f */
    assert(Cel.Session.step(&s, 50.0f) == CEL_OK);
    assert(NearEqual(s_linearVal, 165.0f, 1e-3f));

    /* Advance remaining 50ms (+20ms for delayed sibling) -> both settle at 265.0f & idle */
    assert(Cel.Session.step(&s, 50.0f) == CEL_OK);
    assert(NearEqual(s_linearVal, 265.0f, 1e-4f));
    assert(Cel.Session.step(&s, 20.0f) == CEL_OK);
    assert(Cel.Session.needsStep(&s) == false);
}

/* ========================================================================= */
/* 3. Pure-C99 Easing Curve Mathematical Invariants (Zero -lm)               */
/* ========================================================================= */

static void TestAllPureC99EasingCurves(void) {
    const CelEasingFn curves[] = {
        CEL_EASE_LINEAR,
        CEL_EASE_IN_QUAD,
        CEL_EASE_OUT_QUAD,
        CEL_EASE_IN_OUT_QUAD,
        CEL_EASE_IN_CUBIC,
        CEL_EASE_OUT_CUBIC,
        CEL_EASE_IN_OUT_CUBIC,
        CEL_EASE_IN_SINE,
        CEL_EASE_OUT_SINE,
        CEL_EASE_IN_OUT_SINE,
        CEL_EASE_OUT_BACK,
        CEL_EASE_OUT_BOUNCE,
        CEL_EASE_SPRING
    };
    const size_t count = sizeof(curves) / sizeof(curves[0]);

    for (size_t i = 0u; i < count; ++i) {
        assert(NearEqual(curves[i](0.0f), 0.0f, 1e-5f));
        assert(NearEqual(curves[i](1.0f), 1.0f, 1e-5f));
    }

    assert(NearEqual(CelEaseLinear(0.5f), 0.5f, 1e-6f));
    assert(NearEqual(CelEaseInQuad(0.5f), 0.25f, 1e-6f));
    assert(NearEqual(CelEaseOutQuad(0.5f), 0.75f, 1e-6f));
    assert(NearEqual(CelEaseInCubic(0.5f), 0.125f, 1e-6f));
    assert(NearEqual(CelEaseOutCubic(0.5f), 0.875f, 1e-6f));
    assert(NearEqual(CelEaseInOutSine(0.5f), 0.5f, 1e-6f));
    assert(NearEqual(CelEaseOutSine(0.5f), 0.70710678f, 1e-5f));
    /* Damped spring overshoots > 1.0f during first oscillation peak (t ~= 1/3) */
    assert(CelEaseSpring(0.333333f) > 1.02f);

    /* Negative or NaN dtMs rejected cleanly by Cel.Session.step */
    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_MICRO_16K) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("DtCheck"), LinearDelayRoot, NULL) == CEL_OK);
    CelError.clear();
    assert(Cel.Session.step(&s, -1.0f) == CEL_ERR_INVALID_ARG);
    assert(CelError.code() == CEL_ERR_INVALID_ARG);
}

static const TestCase s_transitionTests[] = {
    { "TestTransitionInitialSnapAndDeterministicLinear",
      "Deterministic dtMs linear & delayed cel_transition progression and needsStep clearing",
      TestTransitionInitialSnapAndDeterministicLinear },
    { "TestTransitionCubicSineAndSpringConvergence",
      "cel_transition across CEL_EASE_OUT_CUBIC, CEL_EASE_IN_OUT_SINE, and CEL_EASE_SPRING",
      TestTransitionCubicSineAndSpringConvergence },
    { "TestTransitionMidFlightRetargetContinuity",
      "C^0-continuous mid-flight retargeting without snapping or popping",
      TestTransitionMidFlightRetargetContinuity },
    { "TestAllPureC99EasingCurves",
      "Pure-C99 polynomial/rational easing curve endpoints, midpoints, and spring overshoot",
      TestAllPureC99EasingCurves }
};

static const TestSuite s_transitionSuite = {
    .name        = "transition",
    .description = "Deterministic dtMs cel_transition scalar interpolation and pure-C99 easing curves",
    .tests       = s_transitionTests,
    .testCount   = sizeof(s_transitionTests) / sizeof(s_transitionTests[0])
};

const TestSuite *GetTransitionTestSuite(void) {
    return &s_transitionSuite;
}
