/** @file event_state.h
 * @brief 2-tier CELS 1.0 messaging contracts for `cel_example_event`:
 *        Tier-1 intra-composition signals (`cel_signal` / `cel_connect`) and
 *        Tier-2 cross-session / cross-thread worker broadcasts (`cel_broadcast` / `cel_subscribe`).
 */
#ifndef CELS_EXAMPLE_EVENT_STATE_H
#define CELS_EXAMPLE_EVENT_STATE_H

#include <cels/cels.h>

/** Tier-1 intra-composition signal (0-lock, 0-frame convergence within one CelSession). */
CelData(LocalSensorSignal,
    (CelStr,  source,     { "ProbeEmitter", 12u }),
    (int32_t, sensorCode, 1),
    (float,   readingPct, 42.5f)
);

/** Tier-1 zero-field trigger signal (`cel_signal(ResetTelemetrySignal)`). */
CelData(ResetTelemetrySignal);

/** Tier-2 cross-session / cross-thread command broadcast sent over CelEngine's ring bus. */
CelData(WorkerRateBroadcast,
    (uint32_t, targetRateHz, 120u),
    (CelStr,   profileTag,   { "HIGH_RATE", 9u })
);

/** Tier-2 telemetry sample broadcast published by secondary & threaded worker sessions. */
CelData(WorkerTelemetryBroadcast,
    (CelStr,   workerName, { "telemetry_bus", 13u }),
    (uint32_t, sampleSeq,  1u),
    (uint32_t, rateHz,     60u),
    (float,    frameCpuMs, 1.15f)
);

/** Reactive dashboard state owned by EventAppRoot on the main UI session. */
CelData(EventDashboardState,
    (CelStr,   lastSignalSource,   { "None", 4u }),
    (CelStr,   lastWorkerName,     { "Awaiting worker...", 18u }),
    (uint32_t, tier1Signals,       0u),
    (uint32_t, tier2Broadcasts,    0u),
    (uint32_t, lastWorkerSeq,      0u),
    (uint32_t, activeWorkerRateHz, 60u),
    (float,    lastSensorPct,      0.0f),
    (float,    lastWorkerCpuMs,    0.0f)
);

/** Worker-local reactive state owned inside each secondary CelEngine worker session. */
CelData(WorkerTelemetryState,
    (uint32_t, sampleSeq, 0u),
    (uint32_t, rateHz,    60u)
);

#endif /* CELS_EXAMPLE_EVENT_STATE_H */
