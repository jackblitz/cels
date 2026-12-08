/** @file app.c
 * @brief Standalone `cel_example_event` demonstrating BOTH Tier-1 intra-composition
 *        `cel_signal` / `cel_connect` AND Tier-2 cross-session / cross-thread
 *        `CelEngine` worker session `cel_broadcast` / `cel_subscribe` telemetry.
 */
#include <cels/cels.h>
#include "event_state.h"
#include "common_events.h"
#include "tui_renderer.h"
#include "tui_runner.h"

/* Section 1 — Static Forward Declarations (Top-Down Reading Order) */
static CelResult SetupTelemetryWorkers(CelEngine *engine, CelSession *mainSession, void *userData);
static void      DriveWorkerTelemetryFrame(CelEngine *engine, CelSession *mainSession, uint32_t frameIdx, void *userData);
void             TelemetryCoSessionRoot(void *userData);
#if CELS_ENABLE_THREADS
void             TelemetryThreadWorkerRoot(void *userData);
#endif
CEL_INLINE void  EventDashboardHud(const EventDashboardState *dash);
CEL_INLINE void  StartupSensorProbe(void);

/* Section 2 — Public Root CelComposition & Entry Point */
CelComposition(EventAppRoot) {
    EventDashboardState *dash = cel_state(EventDashboardState);

    cel_connect(CelKeySignal, sig) {
        if (sig->key == 's' || sig->key == 'S') {
            cel_signal(LocalSensorSignal,
                .source     = CelStr("Keyboard [S]"),
                .sensorCode = 2,
                .readingPct = 84.0f
            );
        } else if (sig->key == 'b' || sig->key == 'B') {
            const uint32_t nextHz = (dash->activeWorkerRateHz == 60u) ? 120u : 60u;
            cel_broadcast(WorkerRateBroadcast,
                .targetRateHz = nextHz,
                .profileTag   = (nextHz == 120u) ? CelStr("TURBO_120HZ") : CelStr("STD_60HZ")
            );
        } else if (sig->key == 'r' || sig->key == 'R') {
            cel_signal(ResetTelemetrySignal);
        }
    }

    /* Tier 1: Same-session 0-frame local signal handling */
    cel_connect(LocalSensorSignal, sig) {
        cel_mutate(dash) {
            this->tier1Signals    += 1u;
            this->lastSignalSource = sig->source;
            this->lastSensorPct    = sig->readingPct;
        }
    }

    cel_connect(ResetTelemetrySignal) {
        cel_mutate(dash) {
            this->tier1Signals    = 0u;
            this->tier2Broadcasts = 0u;
        }
    }

    /* Tier 2: Cross-session & cross-thread broadcast telemetry subscription */
    cel_subscribe(WorkerTelemetryBroadcast, pkt) {
        cel_mutate(dash) {
            this->tier2Broadcasts    += 1u;
            this->lastWorkerName      = pkt->workerName;
            this->lastWorkerSeq       = pkt->sampleSeq;
            this->activeWorkerRateHz  = pkt->rateHz;
            this->lastWorkerCpuMs     = pkt->frameCpuMs;
        }
    }

    StartupSensorProbe();
    EventDashboardHud(dash);
}

int main(int argc, char **argv) {
    return CelTuiRun(argc, argv, (CelTuiAppConfig){
        .title   = CelStr("CELS 2-Tier Messaging & Worker Telemetry"),
        .profile = CEL_PROFILE_TUI_256K,
        .rootId  = CEL_ID("EventAppRoot"),
        .rootFn  = EventAppRoot,
        .onSetup = SetupTelemetryWorkers,
        .onFrame = DriveWorkerTelemetryFrame
    });
}

/* Section 3 — Mid-Level Dashboard & Leaf Probe Composables */
CelComposable(EventDashboardHud, const EventDashboardState *, dash) {
    if (Cel.State.watch(dash) == NULL) {
        return;
    }

    TuiWindow(CelStr("CELS 2-Tier Messaging (Signal + Broadcast)"), CelStr("Profile: TUI 256K"));
    TuiLine(CelString.format("Tier 1 Intra-Session (cel_signal -> cel_connect): %u",
                             (unsigned)dash->tier1Signals));
    TuiLine(CelString.format("  Last Signal: %.*s (load=%.1f%%)",
                             CEL_STR_FMT(dash->lastSignalSource),
                             (double)dash->lastSensorPct));
    TuiDivider();
    TuiLine(CelString.format("Tier 2 Engine Bus (cel_broadcast -> cel_subscribe): %u",
                             (unsigned)dash->tier2Broadcasts));
    TuiLine(CelString.format("  Worker: %.*s | seq=#%u | %u Hz (%.2f ms)",
                             CEL_STR_FMT(dash->lastWorkerName),
                             (unsigned)dash->lastWorkerSeq,
                             (unsigned)dash->activeWorkerRateHz,
                             (double)dash->lastWorkerCpuMs));
    TuiProgressBar(
        CelStr("Sensor"),
        dash->lastSensorPct,
        100.0f,
        CelString.format("%u Hz Bus", (unsigned)dash->activeWorkerRateHz));
    TuiFooter(CelStr("Controls: [S] Signal | [B] Broadcast | [R] Reset | [Q] Quit"));
}

CelComposable(StartupSensorProbe) {
    onAttach {
        cel_signal(LocalSensorSignal,
            .source     = CelStr("StartupSensorProbe (onAttach)"),
            .sensorCode = 1,
            .readingPct = 62.5f
        );
    }
}

/* Section 4 — Secondary & Multi-Threaded CelEngine Worker Sessions */
CelComposition(TelemetryCoSessionRoot) {
    WorkerTelemetryState *worker = cel_state(WorkerTelemetryState);
    Cel.State.watch(worker);

    onAttach {
        cel_broadcast(WorkerTelemetryBroadcast,
            .workerName = CelStr("telemetry_bus"),
            .sampleSeq  = 1u,
            .rateHz     = 60u,
            .frameCpuMs = 0.85f
        );
    }

    cel_subscribe(WorkerRateBroadcast, cmd) {
        cel_mutate(worker) {
            this->rateHz     = cmd->targetRateHz;
            this->sampleSeq += 1u;
        }
        cel_broadcast(WorkerTelemetryBroadcast,
            .workerName = CelStr("telemetry_bus"),
            .sampleSeq  = worker->sampleSeq + 1u,
            .rateHz     = cmd->targetRateHz,
            .frameCpuMs = (cmd->targetRateHz > 60u) ? 1.40f : 0.85f
        );
    }
}

#if CELS_ENABLE_THREADS
CelComposition(TelemetryThreadWorkerRoot) {
    WorkerTelemetryState *bg = cel_state(WorkerTelemetryState);
    Cel.State.watch(bg);

    onAttach {
        cel_broadcast(WorkerTelemetryBroadcast,
            .workerName = CelStr("worker_thread"),
            .sampleSeq  = 1u,
            .rateHz     = 60u,
            .frameCpuMs = 0.92f
        );
    }

    cel_subscribe(WorkerRateBroadcast, cmd) {
        cel_mutate(bg) {
            this->rateHz     = cmd->targetRateHz;
            this->sampleSeq += 1u;
        }
        cel_broadcast(WorkerTelemetryBroadcast,
            .workerName = CelStr("worker_thread"),
            .sampleSeq  = bg->sampleSeq + 1u,
            .rateHz     = cmd->targetRateHz,
            .frameCpuMs = 1.08f
        );
    }
}
#endif

static CelResult SetupTelemetryWorkers(CelEngine *engine, CelSession *mainSession, void *userData) {
    (void)mainSession;
    (void)userData;

    CelSession *coSession = NULL;
    CelResult res = Cel.Engine.createSession(
        engine, CelStr("telemetry_bus"), CEL_PROFILE_MICRO_16K, &coSession);
    if (res != CEL_OK) {
        return res;
    }
    res = Cel.Session.attachRoot(
        coSession, CEL_ID("TelemetryCoSessionRoot"), TelemetryCoSessionRoot, NULL);
    if (res != CEL_OK) {
        return res;
    }

#if CELS_ENABLE_THREADS
    res = Cel.Engine.spawnSession(
        engine, CelStr("worker_thread"), CEL_PROFILE_MICRO_16K,
        TelemetryThreadWorkerRoot, NULL, 16u);
    if (res != CEL_OK) {
        return res;
    }
#endif
    return CEL_OK;
}

static void DriveWorkerTelemetryFrame(
    CelEngine  *engine,
    CelSession *mainSession,
    uint32_t    frameIdx,
    void       *userData)
{
    (void)mainSession;
    (void)userData;
    if (frameIdx > 0u && (frameIdx % 5u) == 0u) {
        const WorkerTelemetryBroadcast sample = CelInit(WorkerTelemetryBroadcast,
            .workerName = CelStr("telemetry_bus"),
            .sampleSeq  = (frameIdx / 5u) + 1u,
            .rateHz     = 60u,
            .frameCpuMs = 0.95f
        );
        (void)Cel.Engine.broadcast(
            engine, CEL_TYPE_ID(WorkerTelemetryBroadcast), &sample, sizeof(sample));
    }
}
