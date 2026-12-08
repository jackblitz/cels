/** @file transition.c
 * @brief Pure-C99 easing curves (polynomial quarter-sine & damped spring, zero -lm)
 *        and deterministic session->elapsedClockMs scalar transition stepping.
 */
#define CELS_NO_KWARGS 1
#include "cels/motion.h"

#define CEL_HALF_PI_F 1.5707963267948966f

/* Pure-C99 11th-order polynomial sin((pi/2) * u) on u in [0, 1] (< 6e-8f max error, 0 -lm). */
static float _CelQuarterSin(float u) {
    if (u <= 0.0f) {
        return 0.0f;
    }
    if (u >= 1.0f) {
        return 1.0f;
    }
    const float x  = u * CEL_HALF_PI_F;
    const float x2 = x * x;
    /* Horner evaluation of x * (1 - x^2/6 + x^4/120 - x^6/5040 + x^8/362880 - x^10/39916800) */
    float poly = -1.0f / 39916800.0f;
    poly = (poly * x2) + (1.0f / 362880.0f);
    poly = (poly * x2) - (1.0f / 5040.0f);
    poly = (poly * x2) + (1.0f / 120.0f);
    poly = (poly * x2) - (1.0f / 6.0f);
    poly = (poly * x2) + 1.0f;
    const float s = x * poly;
    if (s < 0.0f) {
        return 0.0f;
    }
    return (s > 1.0f) ? 1.0f : s;
}

/* Pure-C99 exp(-6 * t) on t in [0, 1] via exp(-6*t/8)^8 Taylor polynomial. */
static float _CelExpNeg6(float t) {
    const float r  = -0.75f * t; /* -6*t / 8 in [-0.75, 0] */
    const float e1 = 1.0f + r * (1.0f + r * (0.5f + r * ((1.0f / 6.0f) + r * ((1.0f / 24.0f) + r * (1.0f / 120.0f)))));
    const float e2 = e1 * e1;
    const float e4 = e2 * e2;
    return e4 * e4;
}

/* Pure-C99 cos(3 * pi * t) on t in [0, 1] via quarter-wave symmetry. */
static float _CelCos3Pi(float t) {
    /* 3 * pi * t = 6 * (pi/2) * t; let q = 6 * t in [0, 6] */
    const float   q       = 6.0f * t;
    const int32_t quadrant = (int32_t)q;
    const float   frac     = q - (float)quadrant;
    switch (quadrant & 3) {
        case 0:  return _CelQuarterSin(1.0f - frac);
        case 1:  return -_CelQuarterSin(frac);
        case 2:  return -_CelQuarterSin(1.0f - frac);
        default: return _CelQuarterSin(frac);
    }
}

float CelEaseLinear(float t) {
    return t;
}

float CelEaseInQuad(float t) {
    return t * t;
}

float CelEaseOutQuad(float t) {
    return t * (2.0f - t);
}

float CelEaseInOutQuad(float t) {
    return (t < 0.5f) ? (2.0f * t * t) : (-1.0f + ((4.0f - (2.0f * t)) * t));
}

float CelEaseInCubic(float t) {
    return t * t * t;
}

float CelEaseOutCubic(float t) {
    const float f = t - 1.0f;
    return (f * f * f) + 1.0f;
}

float CelEaseInOutCubic(float t) {
    if (t < 0.5f) {
        return 4.0f * t * t * t;
    }
    const float f = (2.0f * t) - 2.0f;
    return (0.5f * f * f * f) + 1.0f;
}

float CelEaseInSine(float t) {
    return 1.0f - _CelQuarterSin(1.0f - t);
}

float CelEaseOutSine(float t) {
    return _CelQuarterSin(t);
}

float CelEaseInOutSine(float t) {
    if (t <= 0.5f) {
        return 0.5f * (1.0f - _CelQuarterSin(1.0f - (2.0f * t)));
    }
    return 0.5f * (1.0f + _CelQuarterSin((2.0f * t) - 1.0f));
}

float CelEaseOutBack(float t) {
    const float c1 = 1.70158f;
    const float c3 = c1 + 1.0f;
    const float f  = t - 1.0f;
    return 1.0f + (c3 * f * f * f) + (c1 * f * f);
}

float CelEaseOutBounce(float t) {
    const float n1 = 7.5625f;
    const float d1 = 2.75f;
    if (t < (1.0f / d1)) {
        return n1 * t * t;
    }
    if (t < (2.0f / d1)) {
        const float u = t - (1.5f / d1);
        return (n1 * u * u) + 0.75f;
    }
    if (t < (2.5f / d1)) {
        const float u = t - (2.25f / d1);
        return (n1 * u * u) + 0.9375f;
    }
    {
        const float u = t - (2.625f / d1);
        return (n1 * u * u) + 0.984375f;
    }
}

float CelEaseSpring(float t) {
    if (t <= 0.0f) {
        return 0.0f;
    }
    if (t >= 1.0f) {
        return 1.0f;
    }
    return 1.0f - (_CelExpNeg6(t) * _CelCos3Pi(t) * (1.0f - t));
}

float CelTransitionStep(
    CelSession         *session,
    CelTransitionState *state,
    CelId               groupId,
    float               target,
    CelTransitionArgs   args)
{
    if (state == NULL) {
        return target;
    }
    if (session == NULL) {
        session = CelSessionCurrent();
    }
    const CelEasingFn curve = (args.curve != NULL) ? args.curve : CelEaseOutQuad;
    const double      nowMs = (session != NULL) ? session->elapsedClockMs : 0.0;

    if (!state->isInitialized) {
        state->startClockMs  = nowMs;
        state->curve         = curve;
        state->current       = target;
        state->startVal      = target;
        state->targetVal     = target;
        state->durationMs    = args.durationMs;
        state->delayMs       = args.delayMs;
        state->isInitialized = true;
        state->isSettled     = true;
        return target;
    }

    /* C^0-continuous mid-flight retargeting */
    if (state->targetVal != target) {
        state->startVal     = state->current;
        state->targetVal    = target;
        state->startClockMs = nowMs;
        state->durationMs   = args.durationMs;
        state->delayMs      = args.delayMs;
        state->curve        = curve;
        state->isSettled    = false;
    }

    if (state->isSettled) {
        return state->current;
    }

    const double elapsed = (nowMs >= state->startClockMs) ? (nowMs - state->startClockMs) : 0.0;
    if (elapsed < (double)state->delayMs) {
        if (session != NULL && groupId != 0u) {
            _CelSessionInvalidateKey(session, groupId);
        }
        return state->current;
    }

    const double activeMs = elapsed - (double)state->delayMs;
    if (state->durationMs == 0u || activeMs >= (double)state->durationMs) {
        state->current   = state->targetVal;
        state->isSettled = true;
        return state->current;
    }

    float t = (float)(activeMs / (double)state->durationMs);
    if (t < 0.0f) {
        t = 0.0f;
    } else if (t > 1.0f) {
        t = 1.0f;
    }

    const float eased = (state->curve != NULL) ? state->curve(t) : CelEaseOutQuad(t);
    state->current = state->startVal + ((state->targetVal - state->startVal) * eased);

    if (session != NULL && groupId != 0u) {
        _CelSessionInvalidateKey(session, groupId);
    }
    return state->current;
}
