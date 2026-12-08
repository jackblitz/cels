/** @file network_task.h
 * @brief Stackful cooperative CelTask demonstrating `cel_wait(ms)`,
 *        `cel_await(PacketArrivedBroadcast, &pkt, 300u)`, and automatic
 *        `cel_cancel` cleanup on `[C]` cancellation or subtree unmount.
 */
#ifndef CELS_EXAMPLE_NETWORK_TASK_H
#define CELS_EXAMPLE_NETWORK_TASK_H

#include "network_state.h"

/**
 * Multi-stage network synchronization coroutine.
 *
 * Unmounting this task (e.g. pressing `[C]` to flip `state->isSyncing = false`)
 * automatically invokes `cel_cancel`, cleaning up waiters and updating state.
 */
CelTask(SyncJobTask, NetworkSyncState *, syncState) {
    cel_cancel {
        if (syncState != NULL) {
            cel_mutate(syncState) {
                this->phase         = SYNC_CANCELLED;
                this->isSyncing     = false;
                this->statusMessage = CelStr("Cancelled -- fiber & packet waiter cleaned up");
            }
        }
    }

    cel_run {
        if (syncState == NULL) {
            return;
        }

        /* Stage 1: Non-blocking simulated TLS handshake via deterministic dtMs timer */
        cel_mutate(syncState) {
            this->phase         = SYNC_CONNECTING;
            this->statusMessage = CelStr("Stage 1/3: TLS handshake (cel_wait 64ms)...");
        }
        cel_wait(64u);

        /* Stage 2: Suspend coroutine awaiting PacketArrivedBroadcast (300ms deadline) */
        cel_mutate(syncState) {
            this->phase         = SYNC_AWAITING_PACKET;
            this->statusMessage = CelStr("Stage 2/3: cel_await(PacketArrivedBroadcast, 300ms)");
        }
        PacketArrivedBroadcast pkt = CelInit(PacketArrivedBroadcast);
        const bool received = cel_await(PacketArrivedBroadcast, &pkt, 300u);
        if (!received) {
            cel_mutate(syncState) {
                this->phase         = SYNC_TIMED_OUT;
                this->isSyncing     = false;
                this->statusMessage = CelStr("Timed out after 300ms waiting for packet");
            }
            return;
        }

        /* Stage 3: Apply received packet delta and complete */
        cel_mutate(syncState) {
            this->phase          = SYNC_APPLYING_DELTA;
            this->lastPacketSeq  = pkt.seq;
            this->lastBytes      = pkt.payloadBytes;
            this->statusMessage  = CelStr("Stage 3/3: Verifying delta checksum (cel_wait 48ms)");
        }
        cel_wait(48u);

        cel_mutate(syncState) {
            this->phase          = SYNC_COMPLETED;
            this->packetsSynced += 1u;
            this->isSyncing      = false;
            this->statusMessage  = CelStr("Sync completed -- snapshot applied cleanly");
        }
    }
}

#endif /* CELS_EXAMPLE_NETWORK_TASK_H */
