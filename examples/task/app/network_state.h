/** @file network_state.h
 * @brief Reactive sync state and broadcast packet contracts for cel_example_task.
 */
#ifndef CELS_EXAMPLE_NETWORK_STATE_H
#define CELS_EXAMPLE_NETWORK_STATE_H

#include <cels/cels.h>

typedef enum SyncPhase {
    SYNC_IDLE            = 0,
    SYNC_CONNECTING      = 1,
    SYNC_AWAITING_PACKET = 2,
    SYNC_APPLYING_DELTA  = 3,
    SYNC_COMPLETED       = 4,
    SYNC_TIMED_OUT       = 5,
    SYNC_CANCELLED       = 6
} SyncPhase;

typedef enum SyncCommand {
    SYNC_CMD_CANCEL      = 1,
    SYNC_CMD_RESTART     = 2,
    SYNC_CMD_EMIT_PACKET = 3
} SyncCommand;

/** Hoisted reactive state mutated cooperatively by SyncJobTask across frames. */
CelData(NetworkSyncState,
    (CelStr,   endpoint,      { "sync.cels.internal:7777", 23u }),
    (CelStr,   statusMessage, { "Ready to start sync job", 23u }),
    (uint32_t, packetsSynced, 0u),
    (uint32_t, lastPacketSeq, 0u),
    (uint32_t, lastBytes,     0u),
    (int32_t,  phase,         SYNC_CONNECTING),
    (bool,     isSyncing,     true)
);

/** Tier-2 broadcast packet awaited by SyncJobTask via `cel_await(..., 300u)`. */
CelData(PacketArrivedBroadcast,
    (uint32_t, seq,          1u),
    (uint32_t, payloadBytes, 1024u),
    (CelStr,   channel,      { "STATE_SNAPSHOT", 14u })
);

/** Tier-1 intra-session control command signal. */
CelData(SyncCommandSignal,
    (int32_t, command, SYNC_CMD_RESTART)
);

#endif /* CELS_EXAMPLE_NETWORK_STATE_H */
