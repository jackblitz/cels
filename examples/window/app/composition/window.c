/** @file window.c
 * @brief Root composition for cel_example_window in top-down reading order.
 */
#include "window.h"
#include "window_content.h"
#include "common_events.h"

/* Section 1 — Static Forward Declarations */
static void DispatchWindowKey(int32_t key);
static void ApplyWindowAction(WindowState *win, int32_t action);

/* Section 2 — Public Root CelComposition (First Function in the File) */
CelComposition(WindowAppRoot) {
    WindowState *win = cel_state(WindowState);

    cel_connect(CelKeySignal, sig) {
        DispatchWindowKey(sig->key);
    }

    cel_connect(WindowActionSignal, sig) {
        ApplyWindowAction(win, sig->action);
    }

    WindowContent(win);
}

/* Section 3 — Signal Dispatch & Staged Mutation Helpers */
static void DispatchWindowKey(int32_t key) {
    if (key == 'b' || key == 'B') {
        cel_signal(WindowActionSignal, .action = WINDOW_ACTION_TOGGLE_BADGE);
    } else if (key == '+' || key == '=') {
        cel_signal(WindowActionSignal, .action = WINDOW_ACTION_INCREMENT);
    } else if (key == '-' || key == '_') {
        cel_signal(WindowActionSignal, .action = WINDOW_ACTION_DECREMENT);
    } else if (key == 'q' || key == 'Q') {
        cel_signal(WindowActionSignal, .action = WINDOW_ACTION_CLOSE);
    }
}

static void ApplyWindowAction(WindowState *win, int32_t action) {
    cel_mutate(win) {
        if (action == WINDOW_ACTION_TOGGLE_BADGE) {
            this->showBadge = !this->showBadge;
        } else if (action == WINDOW_ACTION_INCREMENT) {
            this->counter += 1;
        } else if (action == WINDOW_ACTION_DECREMENT) {
            this->counter -= 1;
        } else if (action == WINDOW_ACTION_CLOSE) {
            this->isOpen = false;
            Cel.Engine.requestQuit(NULL);
        }
    }
}
