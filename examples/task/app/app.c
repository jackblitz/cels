/** @file app.c
 * @brief Standalone `cel_example_task` in top-down reading order.
 */
#include <cels/cels.h>
#include "network_state.h"
#include "network_task.h"
#include "common_events.h"
#include "tui_renderer.h"
#include "tui_runner.h"

/* Section 1 — Static Forward Declarations */
static void   SimulateIncomingPacketTick(CelEngine *engine, CelSession *mainSess, uint32_t frameIdx, void *userData);
static CelStr PhaseLabel(int32_t phase, float *outProgress);
CEL_INLINE void NetworkSyncHud(const NetworkSyncState *state);

/* Section 2 — Public Root CelComposition & Entry Point */
CelComposition(TaskAppRoot) {
    NetworkSyncState *sync = cel_state(NetworkSyncState);

    cel_connect(CelKeySignal, sig) {
        if (sig->key == 'c' || sig->key == 'C') {
            cel_signal(SyncCommandSignal, .command = SYNC_CMD_CANCEL);
        } else if (sig->key == 'r' || sig->key == 'R') {
            cel_signal(SyncCommandSignal, .command = SYNC_CMD_RESTART);
        } else if (sig->key == 'p' || sig->key == 'P') {
            cel_signal(SyncCommandSignal, .command = SYNC_CMD_EMIT_PACKET);
        }
    }

    cel_connect(SyncCommandSignal, sig) {
        if (sig->command == SYNC_CMD_CANCEL) {
            cel_mutate(sync) {
                this->isSyncing = false;
            }
        } else if (sig->command == SYNC_CMD_RESTART) {
            cel_mutate(sync) {
                this->isSyncing     = true;
                this->phase         = SYNC_CONNECTING;
                this->statusMessage = CelStr("Restarting SyncJobTask...");
            }
        } else if (sig->command == SYNC_CMD_EMIT_PACKET) {
            cel_broadcast(PacketArrivedBroadcast,
                .seq          = sync->lastPacketSeq + 1u,
                .payloadBytes = 1024u,
                .channel      = CelStr("MANUAL_PACKET")
            );
        }
    }

    NetworkSyncHud(sync);

    /* Unmounting this keyed branch while SyncJobTask is suspended runs cel_cancel! */
    if (sync->isSyncing) {
        cel_key(CEL_ID("TaskApp_ActiveSyncJob")) {
            (void)cel_task(SyncJobTask, sync);
        }
    }
}

int main(int argc, char **argv) {
    return CelTuiRun(argc, argv, (CelTuiAppConfig){
        .title   = CelStr("CELS Cooperative Coroutine Tasks"),
        .profile = CEL_PROFILE_TUI_256K,
        .rootId  = CEL_ID("TaskAppRoot"),
        .rootFn  = TaskAppRoot,
        .onFrame = SimulateIncomingPacketTick
    });
}

/* Section 3 — Mid-Level Declarative HUD Composable */
CelComposable(NetworkSyncHud, const NetworkSyncState *, state) {
    if (Cel.State.watch(state) == NULL) {
        return;
    }

    float        progress = 0.0f;
    const CelStr phaseStr = PhaseLabel(state->phase, &progress);

    TuiWindow(CelStr("CELS Cooperative Task (wait & await)"), CelStr("Profile: TUI 256K"));
    TuiLine(CelString.format("Endpoint:      %.*s", CEL_STR_FMT(state->endpoint)));
    TuiLine(CelString.format("Coroutine:     SyncJobTask (%s)",
                             state->isSyncing ? "MOUNTED / RUNNING" : "UNMOUNTED"));
    TuiLine(CelString.format("Phase:         %.*s", CEL_STR_FMT(phaseStr)));
    TuiLine(CelString.format("Detail:        %.*s", CEL_STR_FMT(state->statusMessage)));
    TuiLine(CelString.format("Synced Count:  %u (last seq=#%u, %u B)",
                             (unsigned)state->packetsSynced,
                             (unsigned)state->lastPacketSeq,
                             (unsigned)state->lastBytes));
    TuiDivider();
    TuiProgressBar(CelStr("Sync Job"), progress, 100.0f, phaseStr);
    TuiFooter(CelStr("Controls: [C] Cancel | [R] Restart | [P] Packet | [Q] Quit"));
}

/* Section 4 — Leaf Helpers & Deterministic Simulated Packet Arrival */
static CelStr PhaseLabel(int32_t phase, float *outProgress) {
    switch ((SyncPhase)phase) {
        case SYNC_CONNECTING:      *outProgress = 30.0f;  return CelStr("CONNECTING");
        case SYNC_AWAITING_PACKET: *outProgress = 60.0f;  return CelStr("AWAITING_PACKET");
        case SYNC_APPLYING_DELTA:  *outProgress = 85.0f;  return CelStr("APPLYING_DELTA");
        case SYNC_COMPLETED:       *outProgress = 100.0f; return CelStr("COMPLETED");
        case SYNC_TIMED_OUT:       *outProgress = 0.0f;   return CelStr("TIMED_OUT");
        case SYNC_CANCELLED:       *outProgress = 0.0f;   return CelStr("CANCELLED");
        case SYNC_IDLE:
        default:                   *outProgress = 0.0f;   return CelStr("IDLE");
    }
}

static void SimulateIncomingPacketTick(
    CelEngine  *engine,
    CelSession *mainSess,
    uint32_t    frameIdx,
    void       *userData)
{
    (void)mainSess;
    (void)userData;
    /* Emit deterministic simulated network arrival every 8 frames (~128ms at 60 FPS) */
    if (frameIdx > 0u && (frameIdx % 8u) == 0u) {
        const PacketArrivedBroadcast pkt = CelInit(PacketArrivedBroadcast,
            .seq          = frameIdx / 8u,
            .payloadBytes = 1024u,
            .channel      = CelStr("AUTO_TELEMETRY")
        );
        (void)Cel.Engine.broadcast(engine, CEL_TYPE_ID(PacketArrivedBroadcast), &pkt, sizeof(pkt));
    }
}
