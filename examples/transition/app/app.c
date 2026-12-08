/** @file app.c
 * @brief Standalone `cel_example_transition` demonstrating `Cel.State.watch` and
 *        deterministic `dtMs`-driven `cel_transition` (`CEL_EASE_OUT_CUBIC` and
 *        `CEL_EASE_SPRING`) with smooth mid-flight retargeting on `[D]` / `[H]`.
 */
#include <cels/cels.h>
#include "transition_state.h"
#include "common_events.h"
#include "tui_renderer.h"
#include "tui_runner.h"

/* Section 1 — Static Forward Declarations (Top-Down Order) */
static float    ClampGauge(float value, float maxGauge);
CEL_INLINE void GaugeMotionHud(const GaugeState *gauge);

/* Section 2 — Public Root CelComposition & Entry Point */
CelComposition(TransitionAppRoot) {
    GaugeState *gauge = cel_state(GaugeState);

    cel_connect(CelKeySignal, sig) {
        if (sig->key == 'd' || sig->key == 'D') {
            cel_signal(GaugeDeltaSignal, .healthDelta = -25.0f, .shieldDelta = -35.0f);
        } else if (sig->key == 'h' || sig->key == 'H') {
            cel_signal(GaugeDeltaSignal, .healthDelta = 25.0f, .shieldDelta = 35.0f);
        }
    }

    cel_connect(GaugeDeltaSignal, sig) {
        cel_mutate(gauge) {
            this->targetHealth   = ClampGauge(this->targetHealth + sig->healthDelta, this->maxGauge);
            this->targetShield   = ClampGauge(this->targetShield + sig->shieldDelta, this->maxGauge);
            this->retargetCount += 1u;
            this->isAlive        = (this->targetHealth > 0.0f);
        }
    }

    GaugeMotionHud(gauge);
}

int main(int argc, char **argv) {
    return CelTuiRun(argc, argv, (CelTuiAppConfig){
        .title   = CelStr("CELS Deterministic Motion & Transitions"),
        .profile = CEL_PROFILE_TUI_256K,
        .rootId  = CEL_ID("TransitionAppRoot"),
        .rootFn  = TransitionAppRoot
    });
}

/* Section 3 — Declarative Motion HUD Composable */
CelComposable(GaugeMotionHud, const GaugeState *, gauge) {
    if (Cel.State.watch(gauge) == NULL) {
        return;
    }

    const float visualHealth = cel_transition(gauge->targetHealth,
        .durationMs = 320u,
        .curve      = CEL_EASE_OUT_CUBIC
    );

    const float visualShield = cel_transition(gauge->targetShield,
        .durationMs = 360u,
        .curve      = CEL_EASE_SPRING
    );

    TuiWindow(CelStr("CELS Temporal Motion & Easing"), CelStr("Profile: TUI 256K"));
    TuiLine(CelString.format("Health Target / Visual: %5.1f -> %5.1f / %5.1f HP",
                             (double)gauge->targetHealth,
                             (double)visualHealth,
                             (double)gauge->maxGauge));
    TuiLine(CelString.format("Shield Target / Visual: %5.1f -> %5.1f / %5.1f SP",
                             (double)gauge->targetShield,
                             (double)visualShield,
                             (double)gauge->maxGauge));
    TuiLine(CelString.format("Player Status:          %s  (Retargets: %u)",
                             gauge->isAlive ? "ALIVE" : "DEFEATED",
                             (unsigned)gauge->retargetCount));
    TuiDivider();
    TuiProgressBar(CelStr("Health"), visualHealth, gauge->maxGauge, CelStr("OUT_CUBIC 320ms"));
    TuiProgressBar(CelStr("Shield"), visualShield, gauge->maxGauge, CelStr("SPRING 360ms"));
    TuiFooter(CelStr("Controls: [D] Damage (-25) | [H] Heal (+25) | [Q] Quit"));
}

/* Section 4 — Pure Scalar Helper */
static float ClampGauge(float value, float maxGauge) {
    if (value < 0.0f) {
        return 0.0f;
    }
    if (value > maxGauge) {
        return maxGauge;
    }
    return value;
}
