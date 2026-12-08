/** @file tui_renderer.h
 * @brief Declarative CELS 1.0 TUI widget helpers (TuiWindow, TuiLine,
 *        TuiProgressBar, TuiBadge, TuiDivider, TuiFooter) using CelLifecycle
 *        (`onAttach` / `onDetach`), `cel_has`, and zero-arena `CelString.format`.
 */
#ifndef CELS_EXAMPLES_TUI_RENDERER_H
#define CELS_EXAMPLES_TUI_RENDERER_H

#include <cels/cels.h>
#include "terminal.h"

/** Reconciled TUI panel component attached declaratively via `cel_has`. */
CelData(TuiPanelComponent,
    (CelStr, title,    { "CELS TUI", 8u }),
    (CelStr, subtitle, { "v1.0.0",   6u }),
    (bool,   mounted,  true)
);

/** Bridges terminal display initialization/shutdown to the reactive session tree. */
CelLifecycle(TuiRendererLifecycle) {
    onAttach {
        CelTerminalInit(CelTerminalIsInteractiveConfigured());
    }
    onDetach {
        CelTerminalShutdown();
    }
}

/** Opens a TUI window frame, attaches terminal lifecycle & component metadata, and draws header. */
CEL_INLINE void TuiWindow(CelStr title, CelStr subtitle) {
    cel_lifecycle(TuiRendererLifecycle);
    cel_has(TuiPanelComponent,
        .title    = title,
        .subtitle = subtitle,
        .mounted  = true
    );
    CelTerminalBeginFrame();
    CelTerminalDrawHeader(title, subtitle);
}

/** Renders a single formatted or literal CelStr line inside the active TUI window. */
CEL_INLINE void TuiLine(CelStr text) {
    CelTerminalDrawLine(text);
}

/** Renders a horizontal divider across the active TUI window. */
CEL_INLINE void TuiDivider(void) {
    CelTerminalDrawDivider();
}

/** Renders a blank spacer row inside the active TUI window. */
CEL_INLINE void TuiEmptyLine(void) {
    CelTerminalDrawEmptyLine();
}

/** Renders a 20-cell progress bar with percentage and trailing annotation. */
CEL_INLINE void TuiProgressBar(CelStr label, float current, float max, CelStr suffix) {
    CelTerminalDrawProgressBar(label, current, max, suffix);
}

/** Renders a bracketed `[TAG] detail` status badge line using the 256 KiB TLS scratch ring. */
CEL_INLINE void TuiBadge(CelStr tag, CelStr detail) {
    CelTerminalDrawLine(
        CelString.format("[%.*s] %.*s", CEL_STR_FMT(tag), CEL_STR_FMT(detail)));
}

/** Renders the control-hint footer and flushes the completed TUI frame. */
CEL_INLINE void TuiFooter(CelStr controls) {
    CelTerminalDrawFooter(controls);
    CelTerminalEndFrame();
}

#endif /* CELS_EXAMPLES_TUI_RENDERER_H */
