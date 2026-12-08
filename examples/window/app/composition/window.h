/** @file window.h
 * @brief Data contracts and root composition prototype for cel_example_window.
 */
#ifndef CELS_EXAMPLE_WINDOW_H
#define CELS_EXAMPLE_WINDOW_H

#include <cels/cels.h>

typedef enum WindowAction {
    WINDOW_ACTION_TOGGLE_BADGE = 1,
    WINDOW_ACTION_INCREMENT    = 2,
    WINDOW_ACTION_DECREMENT    = 3,
    WINDOW_ACTION_CLOSE        = 4
} WindowAction;

/** Hoisted reactive window state with zero-safe CelData defaults & reflection schema. */
CelData(WindowState,
    (CelStr,  title,     { "CELS Declarative Window", 23u }),
    (int32_t, width,     800),
    (int32_t, height,    600),
    (int32_t, counter,   0),
    (bool,    isOpen,    true),
    (bool,    showBadge, true)
);

/** Tier-1 intra-composition command signal dispatched up to WindowAppRoot. */
CelData(WindowActionSignal,
    (int32_t, action, WINDOW_ACTION_TOGGLE_BADGE)
);

/** Root composition owning WindowState and dispatching keyboard/command signals. */
void WindowAppRoot(void *userData);

#endif /* CELS_EXAMPLE_WINDOW_H */
