/** @file window_content.c
 * @brief Multi-TU WindowContent composable demonstrating hoisted `Cel.State.watch`,
 *        `cel_remember`, upward `cel_connect`, and `cel_key` branch pruning.
 */
#include "window_content.h"
#include "status_badge.h"
#include "tui_renderer.h"

/* Section 1 — Static Forward Declarations */
static void ComposeBadgeRegion(const WindowState *win, uint32_t renderEpoch);

/* Section 2 — Public Cross-TU Composable (Top-Down Order) */
CelComposableDef(WindowContent, const WindowState *, win) {
    uint32_t *renderPass = cel_remember(uint32_t, 0u);
    CelStr   *lastEvent  = cel_remember(CelStr, CelStr("Awaiting child signal..."));
    int32_t  *lastId     = cel_remember(int32_t, 0);

    if (Cel.State.watch(win) == NULL) {
        return;
    }
    *renderPass += 1u;

    cel_connect(BadgeLifecycleSignal, sig) {
        *lastEvent = sig->message;
        *lastId    = sig->badgeId;
    }

    TuiWindow(win->title, CelStr("Profile: TUI 256K"));
    TuiLine(CelString.format("Dimensions:    %d x %d px (%s)",
                             (int)win->width, (int)win->height,
                             win->isOpen ? "OPEN" : "CLOSED"));
    TuiLine(CelString.format("Counter:       %+d  (Render Pass #%u)",
                             (int)win->counter, (unsigned)*renderPass));
    TuiLine(CelString.format("Badge Branch:  %s",
                             win->showBadge ? "MOUNTED (cel_key active)" : "PRUNED (unmounted)"));
    TuiLine(CelString.format("Child Signal:  %.*s (id=%d)",
                             CEL_STR_FMT(*lastEvent), (int)*lastId));
    TuiDivider();
    ComposeBadgeRegion(win, *renderPass);
    TuiFooter(CelStr("Controls: [B] Toggle Badge | [+]/[-] Counter | [Q] Quit"));
}

/* Section 3 — Keyed Structural Conditional Subtree */
static void ComposeBadgeRegion(const WindowState *win, uint32_t renderEpoch) {
    if (win->showBadge) {
        cel_key(CEL_ID("Window_StatusBadge_Mounted")) {
            StatusBadge(win, renderEpoch);
        }
    } else {
        cel_key(CEL_ID("Window_StatusBadge_Hidden")) {
            TuiBadge(CelStr("PRUNED"), CelStr("StatusBadge unmounted; press [B] to remount"));
        }
    }
}
