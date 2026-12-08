/** @file status_badge.h
 * @brief Leaf StatusBadge composable watching hoisted `win` and emitting
 *        `BadgeLifecycleSignal` on mount (`onAttach`).
 */
#ifndef CELS_EXAMPLE_STATUS_BADGE_H
#define CELS_EXAMPLE_STATUS_BADGE_H

#include "window.h"
#include "tui_renderer.h"

/** Upward Tier-1 signal emitted when StatusBadge mounts into the active tree. */
CelData(BadgeLifecycleSignal,
    (int32_t, badgeId, 101),
    (CelStr,  message, { "StatusBadge mounted into window tree", 36u })
);

/** Leaf composable demonstrating narrow hoisted `Cel.State.watch(win)` & `onAttach`. */
CelComposable(StatusBadge, const WindowState *, win, uint32_t, renderEpoch) {
    (void)renderEpoch;
    onAttach {
        cel_signal(BadgeLifecycleSignal,
            .badgeId = 101,
            .message = CelStr("StatusBadge mounted into window tree")
        );
    }

    if (Cel.State.watch(win) == NULL) {
        return;
    }

    TuiBadge(
        CelStr("BADGE #101"),
        CelString.format("ACTIVE | Counter=%d | Viewport=%dx%d",
                         (int)win->counter, (int)win->width, (int)win->height));
}

#endif /* CELS_EXAMPLE_STATUS_BADGE_H */
