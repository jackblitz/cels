/** @file tui_runner.h
 * @brief Shared single-binary CELS 1.0 TUI application runner supporting
 *        headless deterministic stepping (`--once`, `--frames <N>`, `--key <ch>`)
 *        and live 60 FPS interactive terminal sessions.
 */
#ifndef CELS_EXAMPLES_TUI_RUNNER_H
#define CELS_EXAMPLES_TUI_RUNNER_H

#include <cels/cels.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef CelResult (*CelTuiSetupFn)(CelEngine *engine, CelSession *mainSession, void *userData);
typedef void      (*CelTuiFrameHookFn)(CelEngine *engine, CelSession *mainSession, uint32_t frameIdx, void *userData);

typedef struct CelTuiAppConfig {
    CelStr            title;
    CelProfile        profile;
    CelId             rootId;
    CelRootFn         rootFn;
    void             *userData;
    CelTuiSetupFn     onSetup;
    CelTuiFrameHookFn onFrame;
} CelTuiAppConfig;

/**
 * Runs a standalone CELS 1.0 TUI application:
 *   - `--once`       : Executes 1 deterministic 16.0f ms step in headless mode and exits 0.
 *   - `--frames <N>` : Executes N deterministic 16.0f ms steps in headless mode and exits 0.
 *   - `--key <ch>`   : Injects synthetic `CelKeySignal` key(s) deterministically in headless runs.
 *   - `--keys <seq>` : Injects a sequence of synthetic `CelKeySignal` characters across frames.
 *   - (no flags)     : Runs an interactive 60 FPS TUI loop until `[Q]` or `Cel.Engine.shouldQuit`.
 */
int CelTuiRun(int argc, char **argv, CelTuiAppConfig config);

#ifdef __cplusplus
}
#endif

#endif /* CELS_EXAMPLES_TUI_RUNNER_H */
