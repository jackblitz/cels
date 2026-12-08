/** @file common_events.h
 * @brief Shared keyboard input signal contract for CELS 1.0 standalone TUI examples.
 */
#ifndef CELS_EXAMPLES_COMMON_EVENTS_H
#define CELS_EXAMPLES_COMMON_EVENTS_H

#include <cels/cels.h>

/**
 * Keyboard input signal emitted into the main session by CelTuiRun on key press
 * or headless `--key <ch>` injection. Handled via `cel_connect(CelKeySignal, sig)`.
 */
CelData(CelKeySignal,
    (int32_t, key, 0)
);

#endif /* CELS_EXAMPLES_COMMON_EVENTS_H */
